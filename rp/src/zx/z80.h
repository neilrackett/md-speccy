#pragma once
/*#
    # z80.h

    A cycle-stepped Z80 emulator in a C header.

    Do this:
    ~~~~C
    #define CHIPS_IMPL
    ~~~~
    before you include this file in *one* C or C++ file to create the
    implementation.

    Optionally provide
    ~~~C
    #define CHIPS_ASSERT(x) your_own_asset_macro(x)
    ~~~

    ## Emulated Pins
    ***********************************
    *           +-----------+         *
    * M1    <---|           |---> A0  *
    * MREQ  <---|           |---> A1  *
    * IORQ  <---|           |---> A2  *
    * RD    <---|           |---> ..  *
    * WR    <---|    Z80    |---> A15 *
    * HALT  <---|           |         *
    * WAIT  --->|           |<--> D0  *
    * INT   --->|           |<--> D1  *
    * NMI   --->|           |<--> ... *
    * RFSH  <---|           |<--> D7  *
    *           +-----------+         *
    ***********************************

    ## Functions

    ~~~C
    uint64_t z80_init(z80_t* cpu);
    ~~~
        Initializes a new z80_t instance, returns initial pin mask to start
        execution at address 0.

    ~~~C
    uint64_t z80_reset(z80_t* cpu)
    ~~~
        Resets a z80_t instance, returns pin mask to start execution at
        address 0.

    ~~~C
    uint64_t z80_tick(z80_t* cpu, uint64_t pins)
    ~~~
        Step the z80_t instance for one clock cycle.

    ~~~C
    uint64_t z80_prefetch(z80_t* cpu, uint16_t new_pc)
    ~~~
        Call this function to force execution to start at a specific
        PC. Use the returned pin mask as argument into the next z80_tick() call.

    ~~~C
    bool z80_opdone(z80_t* cpu)
    ~~~
        Helper function to detect whether the z80_t instance has completed
        an instruction.

    ## HOWTO

    Initialize a new z80_t instance and start ticking it:
    ~~~C
        z80_t cpu;
        uint64_t pins = z80_init(&cpu);
        while (!done) {
            pins = z80_tick(&cpu, pins);
        }
    ~~~
    Since there is no memory attached yet, the CPU will simply run whatever opcode
    bytes are present on the data bus (in this case the data bus is zero, so the CPU
    just runs throught the same NOP over and over).

    Next, add some memory and inspect and modify the pin mask to handle memory accesses:
    ~~~C
        uint8_t mem[(1<<16)] = {0};
        z80_t cpu;
        uint64_t pins = z80_init(&cpu);
        while (!done) {
            pins = z80_tick(&cpu, pins);
            if (pins & Z80_MREQ) {
                const uint16_t addr = Z80_GET_ADDR(pins);
                if (pins & Z80_RD) {
                    uint8_t data = mem[addr];
                    Z80_SET_DATA(pins, data);
                }
                else if (pins & Z80_WR) {
                    uint8_t data = Z80_GET_DATA(pins);
                    mem[addr] = data;
                }
            }
        }
    ~~~
    The CPU will now run through the whole address space executing NOPs (because the memory is
    filled with 0s instead of a valid program). If there would be a valid Z80 program at memory
    address 0, this would be executed instead.

    IO requests are handled the same as memory requests, but instead of the MREQ pin, the
    IORQ pin must be checked:
    ~~~C
        uint8_t mem[(1<<16)] = {0};
        z80_t cpu;
        uint64_t pins = z80_init(&cpu);
        while (!done) {
            pins = z80_tick(&cpu, pins);
            if (pins & Z80_MREQ) {
                const uint16_t addr = Z80_GET_ADDR(pins);
                if (pins & Z80_RD) {
                    uint8_t data = mem[addr];
                    Z80_SET_DATA(pins, data);
                }
                else if (pins & Z80_WR) {
                    uint8_t data = Z80_GET_DATA(pins);
                    mem[addr] = data;
                }
            }
            else if (pins & Z80_IORQ) {
                const uint16_t port = Z80_GET_ADDR(pins);
                if (pins & Z80_RD) {
                    // handle IO input request at port
                    ...
                }
                else if (pins & Z80_WR) {
                    // handle IO output request at port
                    ...
                }
            }
        }
    ~~~

    Handle interrupt acknowledge cycles by checking for Z80_IORQ|Z80_M1:
    ~~~C
        uint8_t mem[(1<<16)] = {0};
        z80_t cpu;
        uint64_t pins = z80_init(&cpu);
        while (!done) {
            pins = z80_tick(&cpu, pins);
            if (pins & Z80_MREQ) {
                const uint16_t addr = Z80_GET_ADDR(pins);
                if (pins & Z80_RD) {
                    uint8_t data = mem[addr];
                    Z80_SET_DATA(pins, data);
                }
                else if (pins & Z80_WR) {
                    uint8_t data = Z80_GET_DATA(pins);
                    mem[addr] = data;
                }
            }
            else if (pins & Z80_IORQ) {
                const uint16_t addr = Z80_GET_ADDR(pins);
                if (pins & Z80_M1) {
                    // an interrupt acknowledge cycle, depending on the emulated system,
                    // put either an instruction byte, or an interrupt vector on the data bus
                    Z80_SET_DATA(pins, opcode_or_intvec);
                }
                else if (pins & Z80_RD) {
                    // handle IO input request at port `addr`
                    ...
                }
                else if (pins & Z80_WR) {
                    // handle IO output request at port `addr`
                    ...
                }
            }
        }
    ~~~

    To request an interrupt, or inject a wait state just set the respective pin
    (Z80_INT, Z80_NMI, Z80_WAIT), don't forget to clear the pin again later (the
    details on when those pins are set and cleared depend heavily on the
    emulated system).

    !!! note
        NOTE: The Z80_RES pin is currently not emulated. Instead call the `z80_reset()` function.

    To emulate a whole computer system, add the per-tick code for the rest of the system to the
    basic ticking code above.

    If the emulated system uses the Z80 daisychain interrupt protocol (for instance when using
    the Z80 family chips like the PIO or CTC), tick those chips in interrupt priority order and
    set the Z80_IEIO pin before the highest priority chip in the daisychain is ticked:

    ~~~C
        ...
        while (!done) {
            pins = z80_tick(&cpu, pins);
            ...
            // tick Z80 family chips in 'daisychain order':
            pins |= Z80_IEIO;
            ...
            pins = z80ctc_tick(&ctc, pins);
            ...
            pins = z80pio_tick(&pio, pins);
            ...
            // the Z80_INT pin will now be set if any of the chips wants to issue an interrupt request
        }
    ~~~
#*/
/*
    zlib/libpng license

    Copyright (c) 2021 Andre Weissflog
    This software is provided 'as-is', without any express or implied warranty.
    In no event will the authors be held liable for any damages arising from the
    use of this software.
    Permission is granted to anyone to use this software for any purpose,
    including commercial applications, and to alter it and redistribute it
    freely, subject to the following restrictions:
        1. The origin of this software must not be misrepresented; you must not
        claim that you wrote the original software. If you use this software in a
        product, an acknowledgment in the product documentation would be
        appreciated but is not required.
        2. Altered source versions must be plainly marked as such, and must not
        be misrepresented as being the original software.
        3. This notice may not be removed or altered from any source
        distribution.
*/
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// address pins
#define Z80_PIN_A0  (0)
#define Z80_PIN_A1  (1)
#define Z80_PIN_A2  (2)
#define Z80_PIN_A3  (3)
#define Z80_PIN_A4  (4)
#define Z80_PIN_A5  (5)
#define Z80_PIN_A6  (6)
#define Z80_PIN_A7  (7)
#define Z80_PIN_A8  (8)
#define Z80_PIN_A9  (9)
#define Z80_PIN_A10 (10)
#define Z80_PIN_A11 (11)
#define Z80_PIN_A12 (12)
#define Z80_PIN_A13 (13)
#define Z80_PIN_A14 (14)
#define Z80_PIN_A15 (15)

// data pins
#define Z80_PIN_D0  (16)
#define Z80_PIN_D1  (17)
#define Z80_PIN_D2  (18)
#define Z80_PIN_D3  (19)
#define Z80_PIN_D4  (20)
#define Z80_PIN_D5  (21)
#define Z80_PIN_D6  (22)
#define Z80_PIN_D7  (23)

// control pins
#define Z80_PIN_M1    (24)        // machine cycle 1
#define Z80_PIN_MREQ  (25)        // memory request
#define Z80_PIN_IORQ  (26)        // input/output request
#define Z80_PIN_RD    (27)        // read
#define Z80_PIN_WR    (28)        // write
#define Z80_PIN_HALT  (29)        // halt state
#define Z80_PIN_INT   (30)        // interrupt request
#define Z80_PIN_RES   (31)        // reset requested
#define Z80_PIN_NMI   (32)        // non-maskable interrupt
#define Z80_PIN_WAIT  (33)        // wait requested
#define Z80_PIN_RFSH  (34)        // refresh

// virtual pins (for interrupt daisy chain protocol)
#define Z80_PIN_IEIO  (37)      // unified daisy chain 'Interrupt Enable In+Out'
#define Z80_PIN_RETI  (38)      // cpu has decoded a RETI instruction

// pin bit masks
#define Z80_A0    ((uint32_t)1<<Z80_PIN_A0)
#define Z80_A1    ((uint32_t)1<<Z80_PIN_A1)
#define Z80_A2    ((uint32_t)1<<Z80_PIN_A2)
#define Z80_A3    ((uint32_t)1<<Z80_PIN_A3)
#define Z80_A4    ((uint32_t)1<<Z80_PIN_A4)
#define Z80_A5    ((uint32_t)1<<Z80_PIN_A5)
#define Z80_A6    ((uint32_t)1<<Z80_PIN_A6)
#define Z80_A7    ((uint32_t)1<<Z80_PIN_A7)
#define Z80_A8    ((uint32_t)1<<Z80_PIN_A8)
#define Z80_A9    ((uint32_t)1<<Z80_PIN_A9)
#define Z80_A10   ((uint32_t)1<<Z80_PIN_A10)
#define Z80_A11   ((uint32_t)1<<Z80_PIN_A11)
#define Z80_A12   ((uint32_t)1<<Z80_PIN_A12)
#define Z80_A13   ((uint32_t)1<<Z80_PIN_A13)
#define Z80_A14   ((uint32_t)1<<Z80_PIN_A14)
#define Z80_A15   ((uint32_t)1<<Z80_PIN_A15)
#define Z80_D0    ((uint32_t)1<<Z80_PIN_D0)
#define Z80_D1    ((uint32_t)1<<Z80_PIN_D1)
#define Z80_D2    ((uint32_t)1<<Z80_PIN_D2)
#define Z80_D3    ((uint32_t)1<<Z80_PIN_D3)
#define Z80_D4    ((uint32_t)1<<Z80_PIN_D4)
#define Z80_D5    ((uint32_t)1<<Z80_PIN_D5)
#define Z80_D6    ((uint32_t)1<<Z80_PIN_D6)
#define Z80_D7    ((uint32_t)1<<Z80_PIN_D7)
#define Z80_M1    ((uint32_t)1<<Z80_PIN_M1)
#define Z80_MREQ  ((uint32_t)1<<Z80_PIN_MREQ)
#define Z80_IORQ  ((uint32_t)1<<Z80_PIN_IORQ)
#define Z80_RD    ((uint32_t)1<<Z80_PIN_RD)
#define Z80_WR    ((uint32_t)1<<Z80_PIN_WR)
#define Z80_HALT  ((uint32_t)1<<Z80_PIN_HALT)
#define Z80_INT   ((uint32_t)1<<Z80_PIN_INT)
#define Z80_RES   ((uint32_t)1<<Z80_PIN_RES)
/* MODIFIED (md-speccy): the pin mask is 32 bits wide instead of 64, which
   a Cortex-M0+ has no instructions for. Nothing on a Spectrum drives these
   five, whose bits are above 31, so they are constants that are never set. */
#define Z80_NMI  ((uint32_t)0)
#define Z80_WAIT  ((uint32_t)0)
#define Z80_RFSH  ((uint32_t)0)
#define Z80_IEIO  ((uint32_t)0)
#define Z80_RETI  ((uint32_t)0)

#define Z80_CTRL_PIN_MASK (Z80_M1|Z80_MREQ|Z80_IORQ|Z80_RD|Z80_WR|Z80_RFSH)
#define Z80_PIN_MASK (0xFFFFFFFFu)

// pin access helper macros
#define Z80_MAKE_PINS(ctrl, addr, data) ((ctrl)|((data&0xFF)<<16)|((addr)&0xFFFFu))
#define Z80_GET_ADDR(p) ((uint16_t)(p))
#define Z80_SET_ADDR(p,a) {p=((p)&~0xFFFF)|((a)&0xFFFF);}
#define Z80_GET_DATA(p) ((uint8_t)((p)>>16))
#define Z80_SET_DATA(p,d) {p=((p)&~0xFF0000u)|(((d)<<16)&0xFF0000u);}

// status flags
#define Z80_CF (1<<0)           // carry
#define Z80_NF (1<<1)           // add/subtract
#define Z80_VF (1<<2)           // parity/overflow
#define Z80_PF Z80_VF
#define Z80_XF (1<<3)           // undocumented bit 3
#define Z80_HF (1<<4)           // half carry
#define Z80_YF (1<<5)           // undocumented bit 5
#define Z80_ZF (1<<6)           // zero
#define Z80_SF (1<<7)           // sign

// CPU state
typedef struct {
    uint16_t step;      // the currently active decoder step
    uint16_t addr;      // effective address for (HL),(IX+d),(IY+d)
    uint8_t dlatch;     // temporary store for data bus value
    uint8_t opcode;     // current opcode
    uint8_t hlx_idx;    // index into hlx[] for mapping hl to ix or iy (0: hl, 1: ix, 2: iy)
    bool prefix_active; // true if any prefix currently active (only needed in z80_opdone())
    uint32_t pins;      // last pin state, used for NMI detection
    uint32_t int_bits;  // track INT and NMI state
    union { struct { uint8_t pcl; uint8_t pch; }; uint16_t pc; };

    // NOTE: These unions are fine in C, but not C++.
    union { struct { uint8_t f; uint8_t a; }; uint16_t af; };
    union { struct { uint8_t c; uint8_t b; }; uint16_t bc; };
    union { struct { uint8_t e; uint8_t d; }; uint16_t de; };
    union {
        struct {
            union { struct { uint8_t l; uint8_t h; }; uint16_t hl; };
            union { struct { uint8_t ixl; uint8_t ixh; }; uint16_t ix; };
            union { struct { uint8_t iyl; uint8_t iyh; }; uint16_t iy; };
        };
        struct { union { struct { uint8_t l; uint8_t h; }; uint16_t hl; }; } hlx[3];
    };
    union { struct { uint8_t wzl; uint8_t wzh; }; uint16_t wz; };
    union { struct { uint8_t spl; uint8_t sph; }; uint16_t sp; };
    union { struct { uint8_t r; uint8_t i; }; uint16_t ir; };
    uint16_t af2, bc2, de2, hl2; // shadow register bank
    uint8_t im;
    bool iff1, iff2;
} z80_t;

// initialize a new Z80 instance and return initial pin mask
uint32_t z80_init(z80_t* cpu);
// immediately put Z80 into reset state
uint32_t z80_reset(z80_t* cpu);
// MODIFIED (md-speccy): execute up to *left ticks, return new pin mask
uint32_t z80_run(z80_t* cpu, mem_t *mem, uint32_t pins, uint32_t *left);

// force execution to continue at address 'new_pc'
uint32_t z80_prefetch(z80_t* cpu, uint16_t new_pc);
// return true when full instruction has finished
bool z80_opdone(z80_t* cpu);

#ifdef __cplusplus
} // extern C
#endif

//-- IMPLEMENTATION ------------------------------------------------------------
#ifdef CHIPS_IMPL
#include <string.h> // memset
#ifndef CHIPS_ASSERT
#include <assert.h>
#define CHIPS_ASSERT(c) assert(c)
#endif

#if defined(__GNUC__)
#define _Z80_UNREACHABLE __builtin_unreachable()
#elif defined(_MSC_VER)
#define _Z80_UNREACHABLE __assume(0)
#else
#define _Z80_UNREACHABLE
#endif

// values for hlx_idx for mapping HL, IX or IY, used as index into hlx[]
#define _Z80_MAP_HL (0)
#define _Z80_MAP_IX (1)
#define _Z80_MAP_IY (2)

uint32_t z80_init(z80_t* cpu) {
    CHIPS_ASSERT(cpu);
    // initial state as described in 'The Undocumented Z80 Documented'
    memset(cpu, 0, sizeof(z80_t));
    cpu->af = cpu->bc = cpu->de = cpu->hl = 0xFFFF;
    cpu->wz = cpu->sp = cpu->ix = cpu->iy = 0xFFFF;
    cpu->af2 = cpu->bc2 = cpu->de2 = cpu->hl2 = 0xFFFF;
    return z80_prefetch(cpu, 0x0000);
}

uint32_t z80_reset(z80_t* cpu) {
    // reset state as described in 'The Undocumented Z80 Documented'
    memset(cpu, 0, sizeof(z80_t));
    cpu->af = cpu->bc = cpu->de = cpu->hl = 0xFFFF;
    cpu->wz = cpu->sp = cpu->ix = cpu->iy = 0xFFFF;
    cpu->af2 = cpu->bc2 = cpu->de2 = cpu->hl2 = 0xFFFF;
    return z80_prefetch(cpu, 0x0000);
}

bool z80_opdone(z80_t* cpu) {
    // because of the overlapped cycle, the result of the previous
    // instruction is only available in M1/T2
    return ((cpu->pins & (Z80_M1|Z80_RD)) == (Z80_M1|Z80_RD)) && !cpu->prefix_active;
}

static inline uint32_t _z80_halt(z80_t* cpu, uint32_t pins) {
    cpu->pc--;
    return pins | Z80_HALT;
}

// sign+zero+parity lookup table
static const uint8_t _z80_szp_flags[256] = {
  0x44,0x00,0x00,0x04,0x00,0x04,0x04,0x00,0x08,0x0c,0x0c,0x08,0x0c,0x08,0x08,0x0c,
  0x00,0x04,0x04,0x00,0x04,0x00,0x00,0x04,0x0c,0x08,0x08,0x0c,0x08,0x0c,0x0c,0x08,
  0x20,0x24,0x24,0x20,0x24,0x20,0x20,0x24,0x2c,0x28,0x28,0x2c,0x28,0x2c,0x2c,0x28,
  0x24,0x20,0x20,0x24,0x20,0x24,0x24,0x20,0x28,0x2c,0x2c,0x28,0x2c,0x28,0x28,0x2c,
  0x00,0x04,0x04,0x00,0x04,0x00,0x00,0x04,0x0c,0x08,0x08,0x0c,0x08,0x0c,0x0c,0x08,
  0x04,0x00,0x00,0x04,0x00,0x04,0x04,0x00,0x08,0x0c,0x0c,0x08,0x0c,0x08,0x08,0x0c,
  0x24,0x20,0x20,0x24,0x20,0x24,0x24,0x20,0x28,0x2c,0x2c,0x28,0x2c,0x28,0x28,0x2c,
  0x20,0x24,0x24,0x20,0x24,0x20,0x20,0x24,0x2c,0x28,0x28,0x2c,0x28,0x2c,0x2c,0x28,
  0x80,0x84,0x84,0x80,0x84,0x80,0x80,0x84,0x8c,0x88,0x88,0x8c,0x88,0x8c,0x8c,0x88,
  0x84,0x80,0x80,0x84,0x80,0x84,0x84,0x80,0x88,0x8c,0x8c,0x88,0x8c,0x88,0x88,0x8c,
  0xa4,0xa0,0xa0,0xa4,0xa0,0xa4,0xa4,0xa0,0xa8,0xac,0xac,0xa8,0xac,0xa8,0xa8,0xac,
  0xa0,0xa4,0xa4,0xa0,0xa4,0xa0,0xa0,0xa4,0xac,0xa8,0xa8,0xac,0xa8,0xac,0xac,0xa8,
  0x84,0x80,0x80,0x84,0x80,0x84,0x84,0x80,0x88,0x8c,0x8c,0x88,0x8c,0x88,0x88,0x8c,
  0x80,0x84,0x84,0x80,0x84,0x80,0x80,0x84,0x8c,0x88,0x88,0x8c,0x88,0x8c,0x8c,0x88,
  0xa0,0xa4,0xa4,0xa0,0xa4,0xa0,0xa0,0xa4,0xac,0xa8,0xa8,0xac,0xa8,0xac,0xac,0xa8,
  0xa4,0xa0,0xa0,0xa4,0xa0,0xa4,0xa4,0xa0,0xa8,0xac,0xac,0xa8,0xac,0xa8,0xa8,0xac,
};

static inline uint8_t _z80_sz_flags(uint8_t val) {
    return (val != 0) ? (val & Z80_SF) : Z80_ZF;
}

static inline uint8_t _z80_szyxch_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return _z80_sz_flags(res) |
        (res & (Z80_YF|Z80_XF)) |
        ((res >> 8) & Z80_CF) |
        ((acc ^ val ^ res) & Z80_HF);
}

static inline uint8_t _z80_add_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return _z80_szyxch_flags(acc, val, res) | ((((val ^ acc ^ 0x80) & (val ^ res)) >> 5) & Z80_VF);
}

static inline uint8_t _z80_sub_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return Z80_NF | _z80_szyxch_flags(acc, val, res) | ((((val ^ acc) & (res ^ acc)) >> 5) & Z80_VF);
}

static inline uint8_t _z80_cp_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return Z80_NF |
        _z80_sz_flags(res) |
        (val & (Z80_YF|Z80_XF)) |
        ((res >> 8) & Z80_CF) |
        ((acc ^ val ^ res) & Z80_HF) |
        ((((val ^ acc) & (res ^ acc)) >> 5) & Z80_VF);
}

static inline uint8_t _z80_sziff2_flags(z80_t* cpu, uint8_t val) {
    return (cpu->f & Z80_CF) | _z80_sz_flags(val) | (val & (Z80_YF|Z80_XF)) | (cpu->iff2 ? Z80_PF : 0);
}

static inline void _z80_add8(z80_t* cpu, uint8_t val) {
    uint32_t res = cpu->a + val;
    cpu->f = _z80_add_flags(cpu->a, val, res);
    cpu->a = (uint8_t)res;
}

static inline void _z80_adc8(z80_t* cpu, uint8_t val) {
    uint32_t res = cpu->a + val + (cpu->f & Z80_CF);
    cpu->f = _z80_add_flags(cpu->a, val, res);
    cpu->a = (uint8_t)res;
}

static inline void _z80_sub8(z80_t* cpu, uint8_t val) {
    uint32_t res = (uint32_t) ((int)cpu->a - (int)val);
    cpu->f = _z80_sub_flags(cpu->a, val, res);
    cpu->a = (uint8_t)res;
}

static inline void _z80_sbc8(z80_t* cpu, uint8_t val) {
    uint32_t res = (uint32_t) ((int)cpu->a - (int)val - (cpu->f & Z80_CF));
    cpu->f = _z80_sub_flags(cpu->a, val, res);
    cpu->a = (uint8_t)res;
}

static inline void _z80_and8(z80_t* cpu, uint8_t val) {
    cpu->a &= val;
    cpu->f = _z80_szp_flags[cpu->a] | Z80_HF;
}

static inline void _z80_xor8(z80_t* cpu, uint8_t val) {
    cpu->a ^= val;
    cpu->f = _z80_szp_flags[cpu->a];
}

static inline void _z80_or8(z80_t* cpu, uint8_t val) {
    cpu->a |= val;
    cpu->f = _z80_szp_flags[cpu->a];
}

static inline void _z80_cp8(z80_t* cpu, uint8_t val) {
    uint32_t res = (uint32_t) ((int)cpu->a - (int)val);
    cpu->f = _z80_cp_flags(cpu->a, val, res);
}

static inline void _z80_neg8(z80_t* cpu) {
    uint32_t res = (uint32_t) (0 - (int)cpu->a);
    cpu->f = _z80_sub_flags(0, cpu->a, res);
    cpu->a = (uint8_t)res;
}

static inline uint8_t _z80_inc8(z80_t* cpu, uint8_t val) {
    uint8_t res = val + 1;
    uint8_t f = _z80_sz_flags(res) | (res & (Z80_XF|Z80_YF)) | ((res ^ val) & Z80_HF);
    if (res == 0x80) {
        f |= Z80_VF;
    }
    cpu->f = f | (cpu->f & Z80_CF);
    return res;
}

static inline uint8_t _z80_dec8(z80_t* cpu, uint8_t val) {
    uint8_t res = val - 1;
    uint8_t f = Z80_NF | _z80_sz_flags(res) | (res & (Z80_XF|Z80_YF)) | ((res ^ val) & Z80_HF);
    if (res == 0x7F) {
        f |= Z80_VF;
    }
    cpu->f = f | (cpu->f & Z80_CF);
    return res;
}

static inline void _z80_ex_de_hl(z80_t* cpu) {
    uint16_t tmp = cpu->hl;
    cpu->hl = cpu->de;
    cpu->de = tmp;
}

static inline void _z80_ex_af_af2(z80_t* cpu) {
    uint16_t tmp = cpu->af2;
    cpu->af2 = cpu->af;
    cpu->af = tmp;
}

static inline void _z80_exx(z80_t* cpu) {
    uint16_t tmp;
    tmp = cpu->bc; cpu->bc = cpu->bc2; cpu->bc2 = tmp;
    tmp = cpu->de; cpu->de = cpu->de2; cpu->de2 = tmp;
    tmp = cpu->hl; cpu->hl = cpu->hl2; cpu->hl2 = tmp;
}

static inline void _z80_rlca(z80_t* cpu) {
    uint8_t res = (cpu->a << 1) | (cpu->a >> 7);
    cpu->f = ((cpu->a >> 7) & Z80_CF) | (cpu->f & (Z80_SF|Z80_ZF|Z80_PF)) | (res & (Z80_YF|Z80_XF));
    cpu->a = res;
}

static inline void _z80_rrca(z80_t* cpu) {
    uint8_t res = (cpu->a >> 1) | (cpu->a << 7);
    cpu->f = (cpu->a & Z80_CF) | (cpu->f & (Z80_SF|Z80_ZF|Z80_PF)) | (res & (Z80_YF|Z80_XF));
    cpu->a = res;
}

static inline void _z80_rla(z80_t* cpu) {
    uint8_t res = (cpu->a << 1) | (cpu->f & Z80_CF);
    cpu->f = ((cpu->a >> 7) & Z80_CF) | (cpu->f & (Z80_SF|Z80_ZF|Z80_PF)) | (res & (Z80_YF|Z80_XF));
    cpu->a = res;
}

static inline void _z80_rra(z80_t* cpu) {
    uint8_t res = (cpu->a >> 1) | ((cpu->f & Z80_CF) << 7);
    cpu->f = (cpu->a & Z80_CF) | (cpu->f & (Z80_SF|Z80_ZF|Z80_PF)) | (res & (Z80_YF|Z80_XF));
    cpu->a = res;
}

static inline void _z80_daa(z80_t* cpu) {
    uint8_t res = cpu->a;
    if (cpu->f & Z80_NF) {
        if (((cpu->a & 0xF)>0x9) || (cpu->f & Z80_HF)) {
            res -= 0x06;
        }
        if ((cpu->a > 0x99) || (cpu->f & Z80_CF)) {
            res -= 0x60;
        }
    }
    else {
        if (((cpu->a & 0xF)>0x9) || (cpu->f & Z80_HF)) {
            res += 0x06;
        }
        if ((cpu->a > 0x99) || (cpu->f & Z80_CF)) {
            res += 0x60;
        }
    }
    cpu->f &= Z80_CF|Z80_NF;
    cpu->f |= (cpu->a > 0x99) ? Z80_CF : 0;
    cpu->f |= (cpu->a ^ res) & Z80_HF;
    cpu->f |= _z80_szp_flags[res];
    cpu->a = res;
}

static inline void _z80_cpl(z80_t* cpu) {
    cpu->a ^= 0xFF;
    cpu->f= (cpu->f & (Z80_SF|Z80_ZF|Z80_PF|Z80_CF)) |Z80_HF|Z80_NF| (cpu->a & (Z80_YF|Z80_XF));
}

static inline void _z80_scf(z80_t* cpu) {
    cpu->f = (cpu->f & (Z80_SF|Z80_ZF|Z80_PF|Z80_CF)) | Z80_CF | (cpu->a & (Z80_YF|Z80_XF));
}

static inline void _z80_ccf(z80_t* cpu) {
    cpu->f = ((cpu->f & (Z80_SF|Z80_ZF|Z80_PF|Z80_CF)) | ((cpu->f & Z80_CF)<<4) | (cpu->a & (Z80_YF|Z80_XF))) ^ Z80_CF;
}

static inline void _z80_add16(z80_t* cpu, uint16_t val) {
    const uint16_t acc = cpu->hlx[cpu->hlx_idx].hl;
    cpu->wz = acc + 1;
    const uint32_t res = acc + val;
    cpu->hlx[cpu->hlx_idx].hl = res;
    cpu->f = (cpu->f & (Z80_SF|Z80_ZF|Z80_VF)) |
             (((acc ^ res ^ val)>>8)&Z80_HF) |
             ((res >> 16) & Z80_CF) |
             ((res >> 8) & (Z80_YF|Z80_XF));
}

static inline void _z80_adc16(z80_t* cpu, uint16_t val) {
    // NOTE: adc is ED-prefixed, so they are never rewired to IX/IY
    const uint16_t acc = cpu->hl;
    cpu->wz = acc + 1;
    const uint32_t res = acc + val + (cpu->f & Z80_CF);
    cpu->hl = res;
    cpu->f = (((val ^ acc ^ 0x8000) & (val ^ res) & 0x8000) >> 13) |
             (((acc ^ res ^ val) >>8 ) & Z80_HF) |
             ((res >> 16) & Z80_CF) |
             ((res >> 8) & (Z80_SF|Z80_YF|Z80_XF)) |
             ((res & 0xFFFF) ? 0 : Z80_ZF);
}

static inline void _z80_sbc16(z80_t* cpu, uint16_t val) {
    // NOTE: sbc is ED-prefixed, so they are never rewired to IX/IY
    const uint16_t acc = cpu->hl;
    cpu->wz = acc + 1;
    const uint32_t res = acc - val - (cpu->f & Z80_CF);
    cpu->hl = res;
    cpu->f = (Z80_NF | (((val ^ acc) & (acc ^ res) & 0x8000) >> 13)) |
             (((acc ^ res ^ val) >> 8) & Z80_HF) |
             ((res >> 16) & Z80_CF) |
             ((res >> 8) & (Z80_SF|Z80_YF|Z80_XF)) |
             ((res & 0xFFFF) ? 0 : Z80_ZF);
}

static inline bool _z80_ldi_ldd(z80_t* cpu, uint8_t val) {
    const uint8_t res = cpu->a + val;
    cpu->bc -= 1;
    cpu->f = (cpu->f & (Z80_SF|Z80_ZF|Z80_CF)) |
             ((res & 2) ? Z80_YF : 0) |
             ((res & 8) ? Z80_XF : 0) |
             (cpu->bc ? Z80_VF : 0);
    return cpu->bc != 0;
}

static inline bool _z80_cpi_cpd(z80_t* cpu, uint8_t val) {
    uint32_t res = (uint32_t) ((int)cpu->a - (int)val);
    cpu->bc -= 1;
    uint8_t f = (cpu->f & Z80_CF)|Z80_NF|_z80_sz_flags(res);
    if ((res & 0xF) > ((uint32_t)cpu->a & 0xF)) {
        f |= Z80_HF;
        res--;
    }
    if (res & 2) { f |= Z80_YF; }
    if (res & 8) { f |= Z80_XF; }
    if (cpu->bc) { f |= Z80_VF; }
    cpu->f = f;
    return (cpu->bc != 0) && !(f & Z80_ZF);
}

static inline bool _z80_ini_ind(z80_t* cpu, uint8_t val, uint8_t c) {
    const uint8_t b = cpu->b;
    uint8_t f = _z80_sz_flags(b) | (b & (Z80_XF|Z80_YF));
    if (val & Z80_SF) { f |= Z80_NF; }
    uint32_t t = (uint32_t)c + val;
    if (t & 0x100) { f |= Z80_HF|Z80_CF; }
    f |= _z80_szp_flags[((uint8_t)(t & 7)) ^ b] & Z80_PF;
    cpu->f = f;
    return (b != 0);
}

static inline bool _z80_outi_outd(z80_t* cpu, uint8_t val) {
    const uint8_t b = cpu->b;
    uint8_t f = _z80_sz_flags(b) | (b & (Z80_XF|Z80_YF));
    if (val & Z80_SF) { f |= Z80_NF; }
    uint32_t t = (uint32_t)cpu->l + val;
    if (t & 0x0100) { f |= Z80_HF|Z80_CF; }
    f |= _z80_szp_flags[((uint8_t)(t & 7)) ^ b] & Z80_PF;
    cpu->f = f;
    return (b != 0);
}

static inline uint8_t _z80_in(z80_t* cpu, uint8_t val) {
    cpu->f = (cpu->f & Z80_CF) | _z80_szp_flags[val];
    return val;
}

static inline uint8_t _z80_rrd(z80_t* cpu, uint8_t val) {
    const uint8_t l = cpu->a & 0x0F;
    cpu->a = (cpu->a & 0xF0) | (val & 0x0F);
    val = (val >> 4) | (l << 4);
    cpu->f = (cpu->f & Z80_CF) | _z80_szp_flags[cpu->a];
    return val;
}

static inline uint8_t _z80_rld(z80_t* cpu, uint8_t val) {
    const uint8_t l = cpu->a & 0x0F;
    cpu->a = (cpu->a & 0xF0) | (val >> 4);
    val = (val << 4) | l;
    cpu->f = (cpu->f & Z80_CF) | _z80_szp_flags[cpu->a];
    return val;
}

static inline uint8_t _z80_rlc(z80_t* cpu, uint8_t val) {
    uint8_t res = (val<<1) | (val>>7);
    cpu->f = _z80_szp_flags[res] | ((val>>7) & Z80_CF);
    return res;
}

static inline uint8_t _z80_rrc(z80_t* cpu, uint8_t val) {
    uint8_t res = (val>>1) | (val<<7);
    cpu->f = _z80_szp_flags[res] | (val & Z80_CF);
    return res;
}

static inline uint8_t _z80_rl(z80_t* cpu, uint8_t val) {
    uint8_t res = (val<<1) | (cpu->f & Z80_CF);
    cpu->f = _z80_szp_flags[res] | ((val>>7) & Z80_CF);
    return res;
}

static inline uint8_t _z80_rr(z80_t* cpu, uint8_t val) {
    uint8_t res = (val>>1) | ((cpu->f & Z80_CF)<<7);
    cpu->f = _z80_szp_flags[res] | (val & Z80_CF);
    return res;
}

static inline uint8_t _z80_sla(z80_t* cpu, uint8_t val) {
    uint8_t res = val<<1;
    cpu->f = _z80_szp_flags[res] | ((val>>7) & Z80_CF);
    return res;
}

static inline uint8_t _z80_sra(z80_t* cpu, uint8_t val) {
    uint8_t res = (val>>1) | (val & 0x80);
    cpu->f = _z80_szp_flags[res] | (val & Z80_CF);
    return res;
}

static inline uint8_t _z80_sll(z80_t* cpu, uint8_t val) {
    uint8_t res = (val<<1) | 1;
    cpu->f = _z80_szp_flags[res] | ((val>>7) & Z80_CF);
    return res;
}

static inline uint8_t _z80_srl(z80_t* cpu, uint8_t val) {
    uint8_t res = val>>1;
    cpu->f = _z80_szp_flags[res] | (val & Z80_CF);
    return res;
}

static inline uint32_t _z80_set_ab(uint32_t pins, uint16_t ab) {
    return (pins & ~0xFFFF) | ab;
}

static inline uint32_t _z80_set_ab_x(uint32_t pins, uint16_t ab, uint32_t x) {
    return (pins & ~0xFFFF) | ab | x;
}

static inline uint32_t _z80_set_ab_db(uint32_t pins, uint16_t ab, uint8_t db) {
    return (pins & ~0xFFFFFF) | (db<<16) | ab;
}

static inline uint32_t _z80_set_ab_db_x(uint32_t pins, uint16_t ab, uint8_t db, uint32_t x) {
    return (pins & ~0xFFFFFF) | (db<<16) | ab | x;
}

static inline uint8_t _z80_get_db(uint32_t pins) {
    return (uint8_t)(pins>>16);
}

// CB-prefix block action
static inline bool _z80_cb_action(z80_t* cpu, uint8_t z0, uint8_t z1) {
    const uint8_t x = cpu->opcode>>6;
    const uint8_t y = (cpu->opcode>>3)&7;
    uint8_t val, res;
    switch (z0) {
        case 0: val = cpu->b; break;
        case 1: val = cpu->c; break;
        case 2: val = cpu->d; break;
        case 3: val = cpu->e; break;
        case 4: val = cpu->h; break;
        case 5: val = cpu->l; break;
        case 6: val = cpu->dlatch; break;   // (HL)
        case 7: val = cpu->a; break;
        default: _Z80_UNREACHABLE;
    }
    switch (x) {
        case 0: // rot/shift
            switch (y) {
                case 0: res = _z80_rlc(cpu, val); break;
                case 1: res = _z80_rrc(cpu, val); break;
                case 2: res = _z80_rl(cpu, val); break;
                case 3: res = _z80_rr(cpu, val); break;
                case 4: res = _z80_sla(cpu, val); break;
                case 5: res = _z80_sra(cpu, val); break;
                case 6: res = _z80_sll(cpu, val); break;
                case 7: res = _z80_srl(cpu, val); break;
                default: _Z80_UNREACHABLE;
            }
            break;
        case 1: // bit
            res = val & (1<<y);
            cpu->f = (cpu->f & Z80_CF) | Z80_HF | (res ? (res & Z80_SF) : (Z80_ZF|Z80_PF));
            if (z0 == 6) {
                cpu->f |= (cpu->wz >> 8) & (Z80_YF|Z80_XF);
            }
            else {
                cpu->f |= val & (Z80_YF|Z80_XF);
            }
            break;
        case 2: // res
            res = val & ~(1 << y);
            break;
        case 3: // set
            res = val | (1 << y);
            break;
        default: _Z80_UNREACHABLE;
    }
    // don't write result back for BIT
    if (x != 1) {
        cpu->dlatch = res;
        switch (z1) {
            case 0: cpu->b = res; break;
            case 1: cpu->c = res; break;
            case 2: cpu->d = res; break;
            case 3: cpu->e = res; break;
            case 4: cpu->h = res; break;
            case 5: cpu->l = res; break;
            case 6: break;   // (HL)
            case 7: cpu->a = res; break;
            default: _Z80_UNREACHABLE;
        }
        return true;
    }
    else {
        return false;
    }
}

// compute the effective memory address for DD+CB/FD+CB instructions
static inline void _z80_ddfdcb_addr(z80_t* cpu, uint32_t pins) {
    uint8_t d = _z80_get_db(pins);
    cpu->addr = cpu->hlx[cpu->hlx_idx].hl + (int8_t)d;
    cpu->wz = cpu->addr;
}

// special case opstate table slots
#define _Z80_OPSTATE_SLOT_CB        (0)
#define _Z80_OPSTATE_SLOT_CBHL      (1)
#define _Z80_OPSTATE_SLOT_DDFDCB    (2)
#define _Z80_OPSTATE_SLOT_INT_IM0   (3)
#define _Z80_OPSTATE_SLOT_INT_IM1   (4)
#define _Z80_OPSTATE_SLOT_INT_IM2   (5)
#define _Z80_OPSTATE_SLOT_NMI       (6)
#define _Z80_OPSTATE_NUM_SPECIAL_OPS (7)

#define _Z80_OPSTATE_STEP_INDIRECT (5)          // see case-branch '6'
#define _Z80_OPSTATE_STEP_INDIRECT_IMM8 (13)    // see case-branch '14'

static const uint16_t _z80_optable[256] = {
      27,  // 00: NOP (M:1 T:4 steps:1)
      28,  // 01: LD BC,nn (M:3 T:10 steps:7)
      35,  // 02: LD (BC),A (M:2 T:7 steps:4)
      39,  // 03: INC BC (M:2 T:6 steps:3)
      42,  // 04: INC B (M:1 T:4 steps:1)
      43,  // 05: DEC B (M:1 T:4 steps:1)
      44,  // 06: LD B,n (M:2 T:7 steps:4)
      48,  // 07: RLCA (M:1 T:4 steps:1)
      49,  // 08: EX AF,AF' (M:1 T:4 steps:1)
      50,  // 09: ADD HL,BC (M:2 T:11 steps:8)
      58,  // 0A: LD A,(BC) (M:2 T:7 steps:4)
      62,  // 0B: DEC BC (M:2 T:6 steps:3)
      65,  // 0C: INC C (M:1 T:4 steps:1)
      66,  // 0D: DEC C (M:1 T:4 steps:1)
      67,  // 0E: LD C,n (M:2 T:7 steps:4)
      71,  // 0F: RRCA (M:1 T:4 steps:1)
      72,  // 10: DJNZ d (M:4 T:13 steps:10)
      82,  // 11: LD DE,nn (M:3 T:10 steps:7)
      89,  // 12: LD (DE),A (M:2 T:7 steps:4)
      93,  // 13: INC DE (M:2 T:6 steps:3)
      96,  // 14: INC D (M:1 T:4 steps:1)
      97,  // 15: DEC D (M:1 T:4 steps:1)
      98,  // 16: LD D,n (M:2 T:7 steps:4)
     102,  // 17: RLA (M:1 T:4 steps:1)
     103,  // 18: JR d (M:3 T:12 steps:9)
     112,  // 19: ADD HL,DE (M:2 T:11 steps:8)
     120,  // 1A: LD A,(DE) (M:2 T:7 steps:4)
     124,  // 1B: DEC DE (M:2 T:6 steps:3)
     127,  // 1C: INC E (M:1 T:4 steps:1)
     128,  // 1D: DEC E (M:1 T:4 steps:1)
     129,  // 1E: LD E,n (M:2 T:7 steps:4)
     133,  // 1F: RRA (M:1 T:4 steps:1)
     134,  // 20: JR NZ,d (M:3 T:12 steps:9)
     143,  // 21: LD HL,nn (M:3 T:10 steps:7)
     150,  // 22: LD (nn),HL (M:5 T:16 steps:13)
     163,  // 23: INC HL (M:2 T:6 steps:3)
     166,  // 24: INC H (M:1 T:4 steps:1)
     167,  // 25: DEC H (M:1 T:4 steps:1)
     168,  // 26: LD H,n (M:2 T:7 steps:4)
     172,  // 27: DAA (M:1 T:4 steps:1)
     173,  // 28: JR Z,d (M:3 T:12 steps:9)
     182,  // 29: ADD HL,HL (M:2 T:11 steps:8)
     190,  // 2A: LD HL,(nn) (M:5 T:16 steps:13)
     203,  // 2B: DEC HL (M:2 T:6 steps:3)
     206,  // 2C: INC L (M:1 T:4 steps:1)
     207,  // 2D: DEC L (M:1 T:4 steps:1)
     208,  // 2E: LD L,n (M:2 T:7 steps:4)
     212,  // 2F: CPL (M:1 T:4 steps:1)
     213,  // 30: JR NC,d (M:3 T:12 steps:9)
     222,  // 31: LD SP,nn (M:3 T:10 steps:7)
     229,  // 32: LD (nn),A (M:4 T:13 steps:10)
     239,  // 33: INC SP (M:2 T:6 steps:3)
     242,  // 34: INC (HL) (M:3 T:11 steps:8)
     250,  // 35: DEC (HL) (M:3 T:11 steps:8)
     258,  // 36: LD (HL),n (M:3 T:10 steps:7)
     265,  // 37: SCF (M:1 T:4 steps:1)
     266,  // 38: JR C,d (M:3 T:12 steps:9)
     275,  // 39: ADD HL,SP (M:2 T:11 steps:8)
     283,  // 3A: LD A,(nn) (M:4 T:13 steps:10)
     293,  // 3B: DEC SP (M:2 T:6 steps:3)
     296,  // 3C: INC A (M:1 T:4 steps:1)
     297,  // 3D: DEC A (M:1 T:4 steps:1)
     298,  // 3E: LD A,n (M:2 T:7 steps:4)
     302,  // 3F: CCF (M:1 T:4 steps:1)
     303,  // 40: LD B,B (M:1 T:4 steps:1)
     304,  // 41: LD B,C (M:1 T:4 steps:1)
     305,  // 42: LD B,D (M:1 T:4 steps:1)
     306,  // 43: LD B,E (M:1 T:4 steps:1)
     307,  // 44: LD B,H (M:1 T:4 steps:1)
     308,  // 45: LD B,L (M:1 T:4 steps:1)
     309,  // 46: LD B,(HL) (M:2 T:7 steps:4)
     313,  // 47: LD B,A (M:1 T:4 steps:1)
     314,  // 48: LD C,B (M:1 T:4 steps:1)
     315,  // 49: LD C,C (M:1 T:4 steps:1)
     316,  // 4A: LD C,D (M:1 T:4 steps:1)
     317,  // 4B: LD C,E (M:1 T:4 steps:1)
     318,  // 4C: LD C,H (M:1 T:4 steps:1)
     319,  // 4D: LD C,L (M:1 T:4 steps:1)
     320,  // 4E: LD C,(HL) (M:2 T:7 steps:4)
     324,  // 4F: LD C,A (M:1 T:4 steps:1)
     325,  // 50: LD D,B (M:1 T:4 steps:1)
     326,  // 51: LD D,C (M:1 T:4 steps:1)
     327,  // 52: LD D,D (M:1 T:4 steps:1)
     328,  // 53: LD D,E (M:1 T:4 steps:1)
     329,  // 54: LD D,H (M:1 T:4 steps:1)
     330,  // 55: LD D,L (M:1 T:4 steps:1)
     331,  // 56: LD D,(HL) (M:2 T:7 steps:4)
     335,  // 57: LD D,A (M:1 T:4 steps:1)
     336,  // 58: LD E,B (M:1 T:4 steps:1)
     337,  // 59: LD E,C (M:1 T:4 steps:1)
     338,  // 5A: LD E,D (M:1 T:4 steps:1)
     339,  // 5B: LD E,E (M:1 T:4 steps:1)
     340,  // 5C: LD E,H (M:1 T:4 steps:1)
     341,  // 5D: LD E,L (M:1 T:4 steps:1)
     342,  // 5E: LD E,(HL) (M:2 T:7 steps:4)
     346,  // 5F: LD E,A (M:1 T:4 steps:1)
     347,  // 60: LD H,B (M:1 T:4 steps:1)
     348,  // 61: LD H,C (M:1 T:4 steps:1)
     349,  // 62: LD H,D (M:1 T:4 steps:1)
     350,  // 63: LD H,E (M:1 T:4 steps:1)
     351,  // 64: LD H,H (M:1 T:4 steps:1)
     352,  // 65: LD H,L (M:1 T:4 steps:1)
     353,  // 66: LD H,(HL) (M:2 T:7 steps:4)
     357,  // 67: LD H,A (M:1 T:4 steps:1)
     358,  // 68: LD L,B (M:1 T:4 steps:1)
     359,  // 69: LD L,C (M:1 T:4 steps:1)
     360,  // 6A: LD L,D (M:1 T:4 steps:1)
     361,  // 6B: LD L,E (M:1 T:4 steps:1)
     362,  // 6C: LD L,H (M:1 T:4 steps:1)
     363,  // 6D: LD L,L (M:1 T:4 steps:1)
     364,  // 6E: LD L,(HL) (M:2 T:7 steps:4)
     368,  // 6F: LD L,A (M:1 T:4 steps:1)
     369,  // 70: LD (HL),B (M:2 T:7 steps:4)
     373,  // 71: LD (HL),C (M:2 T:7 steps:4)
     377,  // 72: LD (HL),D (M:2 T:7 steps:4)
     381,  // 73: LD (HL),E (M:2 T:7 steps:4)
     385,  // 74: LD (HL),H (M:2 T:7 steps:4)
     389,  // 75: LD (HL),L (M:2 T:7 steps:4)
     393,  // 76: HALT (M:1 T:4 steps:1)
     394,  // 77: LD (HL),A (M:2 T:7 steps:4)
     398,  // 78: LD A,B (M:1 T:4 steps:1)
     399,  // 79: LD A,C (M:1 T:4 steps:1)
     400,  // 7A: LD A,D (M:1 T:4 steps:1)
     401,  // 7B: LD A,E (M:1 T:4 steps:1)
     402,  // 7C: LD A,H (M:1 T:4 steps:1)
     403,  // 7D: LD A,L (M:1 T:4 steps:1)
     404,  // 7E: LD A,(HL) (M:2 T:7 steps:4)
     408,  // 7F: LD A,A (M:1 T:4 steps:1)
     409,  // 80: ADD B (M:1 T:4 steps:1)
     410,  // 81: ADD C (M:1 T:4 steps:1)
     411,  // 82: ADD D (M:1 T:4 steps:1)
     412,  // 83: ADD E (M:1 T:4 steps:1)
     413,  // 84: ADD H (M:1 T:4 steps:1)
     414,  // 85: ADD L (M:1 T:4 steps:1)
     415,  // 86: ADD (HL) (M:2 T:7 steps:4)
     419,  // 87: ADD A (M:1 T:4 steps:1)
     420,  // 88: ADC B (M:1 T:4 steps:1)
     421,  // 89: ADC C (M:1 T:4 steps:1)
     422,  // 8A: ADC D (M:1 T:4 steps:1)
     423,  // 8B: ADC E (M:1 T:4 steps:1)
     424,  // 8C: ADC H (M:1 T:4 steps:1)
     425,  // 8D: ADC L (M:1 T:4 steps:1)
     426,  // 8E: ADC (HL) (M:2 T:7 steps:4)
     430,  // 8F: ADC A (M:1 T:4 steps:1)
     431,  // 90: SUB B (M:1 T:4 steps:1)
     432,  // 91: SUB C (M:1 T:4 steps:1)
     433,  // 92: SUB D (M:1 T:4 steps:1)
     434,  // 93: SUB E (M:1 T:4 steps:1)
     435,  // 94: SUB H (M:1 T:4 steps:1)
     436,  // 95: SUB L (M:1 T:4 steps:1)
     437,  // 96: SUB (HL) (M:2 T:7 steps:4)
     441,  // 97: SUB A (M:1 T:4 steps:1)
     442,  // 98: SBC B (M:1 T:4 steps:1)
     443,  // 99: SBC C (M:1 T:4 steps:1)
     444,  // 9A: SBC D (M:1 T:4 steps:1)
     445,  // 9B: SBC E (M:1 T:4 steps:1)
     446,  // 9C: SBC H (M:1 T:4 steps:1)
     447,  // 9D: SBC L (M:1 T:4 steps:1)
     448,  // 9E: SBC (HL) (M:2 T:7 steps:4)
     452,  // 9F: SBC A (M:1 T:4 steps:1)
     453,  // A0: AND B (M:1 T:4 steps:1)
     454,  // A1: AND C (M:1 T:4 steps:1)
     455,  // A2: AND D (M:1 T:4 steps:1)
     456,  // A3: AND E (M:1 T:4 steps:1)
     457,  // A4: AND H (M:1 T:4 steps:1)
     458,  // A5: AND L (M:1 T:4 steps:1)
     459,  // A6: AND (HL) (M:2 T:7 steps:4)
     463,  // A7: AND A (M:1 T:4 steps:1)
     464,  // A8: XOR B (M:1 T:4 steps:1)
     465,  // A9: XOR C (M:1 T:4 steps:1)
     466,  // AA: XOR D (M:1 T:4 steps:1)
     467,  // AB: XOR E (M:1 T:4 steps:1)
     468,  // AC: XOR H (M:1 T:4 steps:1)
     469,  // AD: XOR L (M:1 T:4 steps:1)
     470,  // AE: XOR (HL) (M:2 T:7 steps:4)
     474,  // AF: XOR A (M:1 T:4 steps:1)
     475,  // B0: OR B (M:1 T:4 steps:1)
     476,  // B1: OR C (M:1 T:4 steps:1)
     477,  // B2: OR D (M:1 T:4 steps:1)
     478,  // B3: OR E (M:1 T:4 steps:1)
     479,  // B4: OR H (M:1 T:4 steps:1)
     480,  // B5: OR L (M:1 T:4 steps:1)
     481,  // B6: OR (HL) (M:2 T:7 steps:4)
     485,  // B7: OR A (M:1 T:4 steps:1)
     486,  // B8: CP B (M:1 T:4 steps:1)
     487,  // B9: CP C (M:1 T:4 steps:1)
     488,  // BA: CP D (M:1 T:4 steps:1)
     489,  // BB: CP E (M:1 T:4 steps:1)
     490,  // BC: CP H (M:1 T:4 steps:1)
     491,  // BD: CP L (M:1 T:4 steps:1)
     492,  // BE: CP (HL) (M:2 T:7 steps:4)
     496,  // BF: CP A (M:1 T:4 steps:1)
     497,  // C0: RET NZ (M:4 T:11 steps:8)
     505,  // C1: POP BC (M:3 T:10 steps:7)
     512,  // C2: JP NZ,nn (M:3 T:10 steps:7)
     519,  // C3: JP nn (M:3 T:10 steps:7)
     526,  // C4: CALL NZ,nn (M:6 T:17 steps:14)
     540,  // C5: PUSH BC (M:4 T:11 steps:8)
     548,  // C6: ADD n (M:2 T:7 steps:4)
     552,  // C7: RST 0h (M:4 T:11 steps:8)
     560,  // C8: RET Z (M:4 T:11 steps:8)
     568,  // C9: RET (M:3 T:10 steps:7)
     575,  // CA: JP Z,nn (M:3 T:10 steps:7)
     582,  // CB: CB prefix (M:1 T:4 steps:1)
     583,  // CC: CALL Z,nn (M:6 T:17 steps:14)
     597,  // CD: CALL nn (M:5 T:17 steps:14)
     611,  // CE: ADC n (M:2 T:7 steps:4)
     615,  // CF: RST 8h (M:4 T:11 steps:8)
     623,  // D0: RET NC (M:4 T:11 steps:8)
     631,  // D1: POP DE (M:3 T:10 steps:7)
     638,  // D2: JP NC,nn (M:3 T:10 steps:7)
     645,  // D3: OUT (n),A (M:3 T:11 steps:8)
     653,  // D4: CALL NC,nn (M:6 T:17 steps:14)
     667,  // D5: PUSH DE (M:4 T:11 steps:8)
     675,  // D6: SUB n (M:2 T:7 steps:4)
     679,  // D7: RST 10h (M:4 T:11 steps:8)
     687,  // D8: RET C (M:4 T:11 steps:8)
     695,  // D9: EXX (M:1 T:4 steps:1)
     696,  // DA: JP C,nn (M:3 T:10 steps:7)
     703,  // DB: IN A,(n) (M:3 T:11 steps:8)
     711,  // DC: CALL C,nn (M:6 T:17 steps:14)
     725,  // DD: DD prefix (M:1 T:4 steps:1)
     726,  // DE: SBC n (M:2 T:7 steps:4)
     730,  // DF: RST 18h (M:4 T:11 steps:8)
     738,  // E0: RET PO (M:4 T:11 steps:8)
     746,  // E1: POP HL (M:3 T:10 steps:7)
     753,  // E2: JP PO,nn (M:3 T:10 steps:7)
     760,  // E3: EX (SP),HL (M:5 T:19 steps:16)
     776,  // E4: CALL PO,nn (M:6 T:17 steps:14)
     790,  // E5: PUSH HL (M:4 T:11 steps:8)
     798,  // E6: AND n (M:2 T:7 steps:4)
     802,  // E7: RST 20h (M:4 T:11 steps:8)
     810,  // E8: RET PE (M:4 T:11 steps:8)
     818,  // E9: JP HL (M:1 T:4 steps:1)
     819,  // EA: JP PE,nn (M:3 T:10 steps:7)
     826,  // EB: EX DE,HL (M:1 T:4 steps:1)
     827,  // EC: CALL PE,nn (M:6 T:17 steps:14)
     841,  // ED: ED prefix (M:1 T:4 steps:1)
     842,  // EE: XOR n (M:2 T:7 steps:4)
     846,  // EF: RST 28h (M:4 T:11 steps:8)
     854,  // F0: RET P (M:4 T:11 steps:8)
     862,  // F1: POP AF (M:3 T:10 steps:7)
     869,  // F2: JP P,nn (M:3 T:10 steps:7)
     876,  // F3: DI (M:1 T:4 steps:1)
     877,  // F4: CALL P,nn (M:6 T:17 steps:14)
     891,  // F5: PUSH AF (M:4 T:11 steps:8)
     899,  // F6: OR n (M:2 T:7 steps:4)
     903,  // F7: RST 30h (M:4 T:11 steps:8)
     911,  // F8: RET M (M:4 T:11 steps:8)
     919,  // F9: LD SP,HL (M:2 T:6 steps:3)
     922,  // FA: JP M,nn (M:3 T:10 steps:7)
     929,  // FB: EI (M:1 T:4 steps:1)
     930,  // FC: CALL M,nn (M:6 T:17 steps:14)
     944,  // FD: FD prefix (M:1 T:4 steps:1)
     945,  // FE: CP n (M:2 T:7 steps:4)
     949,  // FF: RST 38h (M:4 T:11 steps:8)
 };

static const uint16_t _z80_ddfd_optable[256] = {
      27,  // 00: NOP (M:1 T:4 steps:1)
      28,  // 01: LD BC,nn (M:3 T:10 steps:7)
      35,  // 02: LD (BC),A (M:2 T:7 steps:4)
      39,  // 03: INC BC (M:2 T:6 steps:3)
      42,  // 04: INC B (M:1 T:4 steps:1)
      43,  // 05: DEC B (M:1 T:4 steps:1)
      44,  // 06: LD B,n (M:2 T:7 steps:4)
      48,  // 07: RLCA (M:1 T:4 steps:1)
      49,  // 08: EX AF,AF' (M:1 T:4 steps:1)
      50,  // 09: ADD HL,BC (M:2 T:11 steps:8)
      58,  // 0A: LD A,(BC) (M:2 T:7 steps:4)
      62,  // 0B: DEC BC (M:2 T:6 steps:3)
      65,  // 0C: INC C (M:1 T:4 steps:1)
      66,  // 0D: DEC C (M:1 T:4 steps:1)
      67,  // 0E: LD C,n (M:2 T:7 steps:4)
      71,  // 0F: RRCA (M:1 T:4 steps:1)
      72,  // 10: DJNZ d (M:4 T:13 steps:10)
      82,  // 11: LD DE,nn (M:3 T:10 steps:7)
      89,  // 12: LD (DE),A (M:2 T:7 steps:4)
      93,  // 13: INC DE (M:2 T:6 steps:3)
      96,  // 14: INC D (M:1 T:4 steps:1)
      97,  // 15: DEC D (M:1 T:4 steps:1)
      98,  // 16: LD D,n (M:2 T:7 steps:4)
     102,  // 17: RLA (M:1 T:4 steps:1)
     103,  // 18: JR d (M:3 T:12 steps:9)
     112,  // 19: ADD HL,DE (M:2 T:11 steps:8)
     120,  // 1A: LD A,(DE) (M:2 T:7 steps:4)
     124,  // 1B: DEC DE (M:2 T:6 steps:3)
     127,  // 1C: INC E (M:1 T:4 steps:1)
     128,  // 1D: DEC E (M:1 T:4 steps:1)
     129,  // 1E: LD E,n (M:2 T:7 steps:4)
     133,  // 1F: RRA (M:1 T:4 steps:1)
     134,  // 20: JR NZ,d (M:3 T:12 steps:9)
     143,  // 21: LD HL,nn (M:3 T:10 steps:7)
     150,  // 22: LD (nn),HL (M:5 T:16 steps:13)
     163,  // 23: INC HL (M:2 T:6 steps:3)
     166,  // 24: INC H (M:1 T:4 steps:1)
     167,  // 25: DEC H (M:1 T:4 steps:1)
     168,  // 26: LD H,n (M:2 T:7 steps:4)
     172,  // 27: DAA (M:1 T:4 steps:1)
     173,  // 28: JR Z,d (M:3 T:12 steps:9)
     182,  // 29: ADD HL,HL (M:2 T:11 steps:8)
     190,  // 2A: LD HL,(nn) (M:5 T:16 steps:13)
     203,  // 2B: DEC HL (M:2 T:6 steps:3)
     206,  // 2C: INC L (M:1 T:4 steps:1)
     207,  // 2D: DEC L (M:1 T:4 steps:1)
     208,  // 2E: LD L,n (M:2 T:7 steps:4)
     212,  // 2F: CPL (M:1 T:4 steps:1)
     213,  // 30: JR NC,d (M:3 T:12 steps:9)
     222,  // 31: LD SP,nn (M:3 T:10 steps:7)
     229,  // 32: LD (nn),A (M:4 T:13 steps:10)
     239,  // 33: INC SP (M:2 T:6 steps:3)
    _Z80_OPSTATE_STEP_INDIRECT,  // 34: INC (HL) (M:3 T:11 steps:8)
    _Z80_OPSTATE_STEP_INDIRECT,  // 35: DEC (HL) (M:3 T:11 steps:8)
    _Z80_OPSTATE_STEP_INDIRECT_IMM8,  // 36: LD (HL),n (M:3 T:10 steps:7)
     265,  // 37: SCF (M:1 T:4 steps:1)
     266,  // 38: JR C,d (M:3 T:12 steps:9)
     275,  // 39: ADD HL,SP (M:2 T:11 steps:8)
     283,  // 3A: LD A,(nn) (M:4 T:13 steps:10)
     293,  // 3B: DEC SP (M:2 T:6 steps:3)
     296,  // 3C: INC A (M:1 T:4 steps:1)
     297,  // 3D: DEC A (M:1 T:4 steps:1)
     298,  // 3E: LD A,n (M:2 T:7 steps:4)
     302,  // 3F: CCF (M:1 T:4 steps:1)
     303,  // 40: LD B,B (M:1 T:4 steps:1)
     304,  // 41: LD B,C (M:1 T:4 steps:1)
     305,  // 42: LD B,D (M:1 T:4 steps:1)
     306,  // 43: LD B,E (M:1 T:4 steps:1)
     307,  // 44: LD B,H (M:1 T:4 steps:1)
     308,  // 45: LD B,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 46: LD B,(HL) (M:2 T:7 steps:4)
     313,  // 47: LD B,A (M:1 T:4 steps:1)
     314,  // 48: LD C,B (M:1 T:4 steps:1)
     315,  // 49: LD C,C (M:1 T:4 steps:1)
     316,  // 4A: LD C,D (M:1 T:4 steps:1)
     317,  // 4B: LD C,E (M:1 T:4 steps:1)
     318,  // 4C: LD C,H (M:1 T:4 steps:1)
     319,  // 4D: LD C,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 4E: LD C,(HL) (M:2 T:7 steps:4)
     324,  // 4F: LD C,A (M:1 T:4 steps:1)
     325,  // 50: LD D,B (M:1 T:4 steps:1)
     326,  // 51: LD D,C (M:1 T:4 steps:1)
     327,  // 52: LD D,D (M:1 T:4 steps:1)
     328,  // 53: LD D,E (M:1 T:4 steps:1)
     329,  // 54: LD D,H (M:1 T:4 steps:1)
     330,  // 55: LD D,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 56: LD D,(HL) (M:2 T:7 steps:4)
     335,  // 57: LD D,A (M:1 T:4 steps:1)
     336,  // 58: LD E,B (M:1 T:4 steps:1)
     337,  // 59: LD E,C (M:1 T:4 steps:1)
     338,  // 5A: LD E,D (M:1 T:4 steps:1)
     339,  // 5B: LD E,E (M:1 T:4 steps:1)
     340,  // 5C: LD E,H (M:1 T:4 steps:1)
     341,  // 5D: LD E,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 5E: LD E,(HL) (M:2 T:7 steps:4)
     346,  // 5F: LD E,A (M:1 T:4 steps:1)
     347,  // 60: LD H,B (M:1 T:4 steps:1)
     348,  // 61: LD H,C (M:1 T:4 steps:1)
     349,  // 62: LD H,D (M:1 T:4 steps:1)
     350,  // 63: LD H,E (M:1 T:4 steps:1)
     351,  // 64: LD H,H (M:1 T:4 steps:1)
     352,  // 65: LD H,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 66: LD H,(HL) (M:2 T:7 steps:4)
     357,  // 67: LD H,A (M:1 T:4 steps:1)
     358,  // 68: LD L,B (M:1 T:4 steps:1)
     359,  // 69: LD L,C (M:1 T:4 steps:1)
     360,  // 6A: LD L,D (M:1 T:4 steps:1)
     361,  // 6B: LD L,E (M:1 T:4 steps:1)
     362,  // 6C: LD L,H (M:1 T:4 steps:1)
     363,  // 6D: LD L,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 6E: LD L,(HL) (M:2 T:7 steps:4)
     368,  // 6F: LD L,A (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 70: LD (HL),B (M:2 T:7 steps:4)
    _Z80_OPSTATE_STEP_INDIRECT,  // 71: LD (HL),C (M:2 T:7 steps:4)
    _Z80_OPSTATE_STEP_INDIRECT,  // 72: LD (HL),D (M:2 T:7 steps:4)
    _Z80_OPSTATE_STEP_INDIRECT,  // 73: LD (HL),E (M:2 T:7 steps:4)
    _Z80_OPSTATE_STEP_INDIRECT,  // 74: LD (HL),H (M:2 T:7 steps:4)
    _Z80_OPSTATE_STEP_INDIRECT,  // 75: LD (HL),L (M:2 T:7 steps:4)
     393,  // 76: HALT (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 77: LD (HL),A (M:2 T:7 steps:4)
     398,  // 78: LD A,B (M:1 T:4 steps:1)
     399,  // 79: LD A,C (M:1 T:4 steps:1)
     400,  // 7A: LD A,D (M:1 T:4 steps:1)
     401,  // 7B: LD A,E (M:1 T:4 steps:1)
     402,  // 7C: LD A,H (M:1 T:4 steps:1)
     403,  // 7D: LD A,L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 7E: LD A,(HL) (M:2 T:7 steps:4)
     408,  // 7F: LD A,A (M:1 T:4 steps:1)
     409,  // 80: ADD B (M:1 T:4 steps:1)
     410,  // 81: ADD C (M:1 T:4 steps:1)
     411,  // 82: ADD D (M:1 T:4 steps:1)
     412,  // 83: ADD E (M:1 T:4 steps:1)
     413,  // 84: ADD H (M:1 T:4 steps:1)
     414,  // 85: ADD L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 86: ADD (HL) (M:2 T:7 steps:4)
     419,  // 87: ADD A (M:1 T:4 steps:1)
     420,  // 88: ADC B (M:1 T:4 steps:1)
     421,  // 89: ADC C (M:1 T:4 steps:1)
     422,  // 8A: ADC D (M:1 T:4 steps:1)
     423,  // 8B: ADC E (M:1 T:4 steps:1)
     424,  // 8C: ADC H (M:1 T:4 steps:1)
     425,  // 8D: ADC L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 8E: ADC (HL) (M:2 T:7 steps:4)
     430,  // 8F: ADC A (M:1 T:4 steps:1)
     431,  // 90: SUB B (M:1 T:4 steps:1)
     432,  // 91: SUB C (M:1 T:4 steps:1)
     433,  // 92: SUB D (M:1 T:4 steps:1)
     434,  // 93: SUB E (M:1 T:4 steps:1)
     435,  // 94: SUB H (M:1 T:4 steps:1)
     436,  // 95: SUB L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 96: SUB (HL) (M:2 T:7 steps:4)
     441,  // 97: SUB A (M:1 T:4 steps:1)
     442,  // 98: SBC B (M:1 T:4 steps:1)
     443,  // 99: SBC C (M:1 T:4 steps:1)
     444,  // 9A: SBC D (M:1 T:4 steps:1)
     445,  // 9B: SBC E (M:1 T:4 steps:1)
     446,  // 9C: SBC H (M:1 T:4 steps:1)
     447,  // 9D: SBC L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // 9E: SBC (HL) (M:2 T:7 steps:4)
     452,  // 9F: SBC A (M:1 T:4 steps:1)
     453,  // A0: AND B (M:1 T:4 steps:1)
     454,  // A1: AND C (M:1 T:4 steps:1)
     455,  // A2: AND D (M:1 T:4 steps:1)
     456,  // A3: AND E (M:1 T:4 steps:1)
     457,  // A4: AND H (M:1 T:4 steps:1)
     458,  // A5: AND L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // A6: AND (HL) (M:2 T:7 steps:4)
     463,  // A7: AND A (M:1 T:4 steps:1)
     464,  // A8: XOR B (M:1 T:4 steps:1)
     465,  // A9: XOR C (M:1 T:4 steps:1)
     466,  // AA: XOR D (M:1 T:4 steps:1)
     467,  // AB: XOR E (M:1 T:4 steps:1)
     468,  // AC: XOR H (M:1 T:4 steps:1)
     469,  // AD: XOR L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // AE: XOR (HL) (M:2 T:7 steps:4)
     474,  // AF: XOR A (M:1 T:4 steps:1)
     475,  // B0: OR B (M:1 T:4 steps:1)
     476,  // B1: OR C (M:1 T:4 steps:1)
     477,  // B2: OR D (M:1 T:4 steps:1)
     478,  // B3: OR E (M:1 T:4 steps:1)
     479,  // B4: OR H (M:1 T:4 steps:1)
     480,  // B5: OR L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // B6: OR (HL) (M:2 T:7 steps:4)
     485,  // B7: OR A (M:1 T:4 steps:1)
     486,  // B8: CP B (M:1 T:4 steps:1)
     487,  // B9: CP C (M:1 T:4 steps:1)
     488,  // BA: CP D (M:1 T:4 steps:1)
     489,  // BB: CP E (M:1 T:4 steps:1)
     490,  // BC: CP H (M:1 T:4 steps:1)
     491,  // BD: CP L (M:1 T:4 steps:1)
    _Z80_OPSTATE_STEP_INDIRECT,  // BE: CP (HL) (M:2 T:7 steps:4)
     496,  // BF: CP A (M:1 T:4 steps:1)
     497,  // C0: RET NZ (M:4 T:11 steps:8)
     505,  // C1: POP BC (M:3 T:10 steps:7)
     512,  // C2: JP NZ,nn (M:3 T:10 steps:7)
     519,  // C3: JP nn (M:3 T:10 steps:7)
     526,  // C4: CALL NZ,nn (M:6 T:17 steps:14)
     540,  // C5: PUSH BC (M:4 T:11 steps:8)
     548,  // C6: ADD n (M:2 T:7 steps:4)
     552,  // C7: RST 0h (M:4 T:11 steps:8)
     560,  // C8: RET Z (M:4 T:11 steps:8)
     568,  // C9: RET (M:3 T:10 steps:7)
     575,  // CA: JP Z,nn (M:3 T:10 steps:7)
     582,  // CB: CB prefix (M:1 T:4 steps:1)
     583,  // CC: CALL Z,nn (M:6 T:17 steps:14)
     597,  // CD: CALL nn (M:5 T:17 steps:14)
     611,  // CE: ADC n (M:2 T:7 steps:4)
     615,  // CF: RST 8h (M:4 T:11 steps:8)
     623,  // D0: RET NC (M:4 T:11 steps:8)
     631,  // D1: POP DE (M:3 T:10 steps:7)
     638,  // D2: JP NC,nn (M:3 T:10 steps:7)
     645,  // D3: OUT (n),A (M:3 T:11 steps:8)
     653,  // D4: CALL NC,nn (M:6 T:17 steps:14)
     667,  // D5: PUSH DE (M:4 T:11 steps:8)
     675,  // D6: SUB n (M:2 T:7 steps:4)
     679,  // D7: RST 10h (M:4 T:11 steps:8)
     687,  // D8: RET C (M:4 T:11 steps:8)
     695,  // D9: EXX (M:1 T:4 steps:1)
     696,  // DA: JP C,nn (M:3 T:10 steps:7)
     703,  // DB: IN A,(n) (M:3 T:11 steps:8)
     711,  // DC: CALL C,nn (M:6 T:17 steps:14)
     725,  // DD: DD prefix (M:1 T:4 steps:1)
     726,  // DE: SBC n (M:2 T:7 steps:4)
     730,  // DF: RST 18h (M:4 T:11 steps:8)
     738,  // E0: RET PO (M:4 T:11 steps:8)
     746,  // E1: POP HL (M:3 T:10 steps:7)
     753,  // E2: JP PO,nn (M:3 T:10 steps:7)
     760,  // E3: EX (SP),HL (M:5 T:19 steps:16)
     776,  // E4: CALL PO,nn (M:6 T:17 steps:14)
     790,  // E5: PUSH HL (M:4 T:11 steps:8)
     798,  // E6: AND n (M:2 T:7 steps:4)
     802,  // E7: RST 20h (M:4 T:11 steps:8)
     810,  // E8: RET PE (M:4 T:11 steps:8)
     818,  // E9: JP HL (M:1 T:4 steps:1)
     819,  // EA: JP PE,nn (M:3 T:10 steps:7)
     826,  // EB: EX DE,HL (M:1 T:4 steps:1)
     827,  // EC: CALL PE,nn (M:6 T:17 steps:14)
     841,  // ED: ED prefix (M:1 T:4 steps:1)
     842,  // EE: XOR n (M:2 T:7 steps:4)
     846,  // EF: RST 28h (M:4 T:11 steps:8)
     854,  // F0: RET P (M:4 T:11 steps:8)
     862,  // F1: POP AF (M:3 T:10 steps:7)
     869,  // F2: JP P,nn (M:3 T:10 steps:7)
     876,  // F3: DI (M:1 T:4 steps:1)
     877,  // F4: CALL P,nn (M:6 T:17 steps:14)
     891,  // F5: PUSH AF (M:4 T:11 steps:8)
     899,  // F6: OR n (M:2 T:7 steps:4)
     903,  // F7: RST 30h (M:4 T:11 steps:8)
     911,  // F8: RET M (M:4 T:11 steps:8)
     919,  // F9: LD SP,HL (M:2 T:6 steps:3)
     922,  // FA: JP M,nn (M:3 T:10 steps:7)
     929,  // FB: EI (M:1 T:4 steps:1)
     930,  // FC: CALL M,nn (M:6 T:17 steps:14)
     944,  // FD: FD prefix (M:1 T:4 steps:1)
     945,  // FE: CP n (M:2 T:7 steps:4)
     949,  // FF: RST 38h (M:4 T:11 steps:8)
 };

static const uint16_t _z80_ed_optable[256] = {
     957,  // 00: ED NOP (M:1 T:4 steps:1)
     957,  // 01: ED NOP (M:1 T:4 steps:1)
     957,  // 02: ED NOP (M:1 T:4 steps:1)
     957,  // 03: ED NOP (M:1 T:4 steps:1)
     957,  // 04: ED NOP (M:1 T:4 steps:1)
     957,  // 05: ED NOP (M:1 T:4 steps:1)
     957,  // 06: ED NOP (M:1 T:4 steps:1)
     957,  // 07: ED NOP (M:1 T:4 steps:1)
     957,  // 08: ED NOP (M:1 T:4 steps:1)
     957,  // 09: ED NOP (M:1 T:4 steps:1)
     957,  // 0A: ED NOP (M:1 T:4 steps:1)
     957,  // 0B: ED NOP (M:1 T:4 steps:1)
     957,  // 0C: ED NOP (M:1 T:4 steps:1)
     957,  // 0D: ED NOP (M:1 T:4 steps:1)
     957,  // 0E: ED NOP (M:1 T:4 steps:1)
     957,  // 0F: ED NOP (M:1 T:4 steps:1)
     957,  // 10: ED NOP (M:1 T:4 steps:1)
     957,  // 11: ED NOP (M:1 T:4 steps:1)
     957,  // 12: ED NOP (M:1 T:4 steps:1)
     957,  // 13: ED NOP (M:1 T:4 steps:1)
     957,  // 14: ED NOP (M:1 T:4 steps:1)
     957,  // 15: ED NOP (M:1 T:4 steps:1)
     957,  // 16: ED NOP (M:1 T:4 steps:1)
     957,  // 17: ED NOP (M:1 T:4 steps:1)
     957,  // 18: ED NOP (M:1 T:4 steps:1)
     957,  // 19: ED NOP (M:1 T:4 steps:1)
     957,  // 1A: ED NOP (M:1 T:4 steps:1)
     957,  // 1B: ED NOP (M:1 T:4 steps:1)
     957,  // 1C: ED NOP (M:1 T:4 steps:1)
     957,  // 1D: ED NOP (M:1 T:4 steps:1)
     957,  // 1E: ED NOP (M:1 T:4 steps:1)
     957,  // 1F: ED NOP (M:1 T:4 steps:1)
     957,  // 20: ED NOP (M:1 T:4 steps:1)
     957,  // 21: ED NOP (M:1 T:4 steps:1)
     957,  // 22: ED NOP (M:1 T:4 steps:1)
     957,  // 23: ED NOP (M:1 T:4 steps:1)
     957,  // 24: ED NOP (M:1 T:4 steps:1)
     957,  // 25: ED NOP (M:1 T:4 steps:1)
     957,  // 26: ED NOP (M:1 T:4 steps:1)
     957,  // 27: ED NOP (M:1 T:4 steps:1)
     957,  // 28: ED NOP (M:1 T:4 steps:1)
     957,  // 29: ED NOP (M:1 T:4 steps:1)
     957,  // 2A: ED NOP (M:1 T:4 steps:1)
     957,  // 2B: ED NOP (M:1 T:4 steps:1)
     957,  // 2C: ED NOP (M:1 T:4 steps:1)
     957,  // 2D: ED NOP (M:1 T:4 steps:1)
     957,  // 2E: ED NOP (M:1 T:4 steps:1)
     957,  // 2F: ED NOP (M:1 T:4 steps:1)
     957,  // 30: ED NOP (M:1 T:4 steps:1)
     957,  // 31: ED NOP (M:1 T:4 steps:1)
     957,  // 32: ED NOP (M:1 T:4 steps:1)
     957,  // 33: ED NOP (M:1 T:4 steps:1)
     957,  // 34: ED NOP (M:1 T:4 steps:1)
     957,  // 35: ED NOP (M:1 T:4 steps:1)
     957,  // 36: ED NOP (M:1 T:4 steps:1)
     957,  // 37: ED NOP (M:1 T:4 steps:1)
     957,  // 38: ED NOP (M:1 T:4 steps:1)
     957,  // 39: ED NOP (M:1 T:4 steps:1)
     957,  // 3A: ED NOP (M:1 T:4 steps:1)
     957,  // 3B: ED NOP (M:1 T:4 steps:1)
     957,  // 3C: ED NOP (M:1 T:4 steps:1)
     957,  // 3D: ED NOP (M:1 T:4 steps:1)
     957,  // 3E: ED NOP (M:1 T:4 steps:1)
     957,  // 3F: ED NOP (M:1 T:4 steps:1)
     958,  // 40: IN B,(C) (M:2 T:8 steps:5)
     963,  // 41: OUT (C),B (M:2 T:8 steps:5)
     968,  // 42: SBC HL,BC (M:2 T:11 steps:8)
     976,  // 43: LD (nn),BC (M:5 T:16 steps:13)
     989,  // 44: NEG (M:1 T:4 steps:1)
     990,  // 45: RETN (M:3 T:10 steps:7)
     997,  // 46: IM 0 (M:1 T:4 steps:1)
     998,  // 47: LD I,A (M:2 T:5 steps:2)
    1000,  // 48: IN C,(C) (M:2 T:8 steps:5)
    1005,  // 49: OUT (C),C (M:2 T:8 steps:5)
    1010,  // 4A: ADC HL,BC (M:2 T:11 steps:8)
    1018,  // 4B: LD BC,(nn) (M:5 T:16 steps:13)
     989,  // 4C: NEG (M:1 T:4 steps:1)
    1031,  // 4D: RETI (M:3 T:10 steps:7)
    1038,  // 4E: IM 0 (M:1 T:4 steps:1)
    1039,  // 4F: LD R,A (M:2 T:5 steps:2)
    1041,  // 50: IN D,(C) (M:2 T:8 steps:5)
    1046,  // 51: OUT (C),D (M:2 T:8 steps:5)
    1051,  // 52: SBC HL,DE (M:2 T:11 steps:8)
    1059,  // 53: LD (nn),DE (M:5 T:16 steps:13)
     989,  // 54: NEG (M:1 T:4 steps:1)
    1031,  // 55: RETI (M:3 T:10 steps:7)
    1072,  // 56: IM 1 (M:1 T:4 steps:1)
    1073,  // 57: LD A,I (M:2 T:5 steps:2)
    1075,  // 58: IN E,(C) (M:2 T:8 steps:5)
    1080,  // 59: OUT (C),E (M:2 T:8 steps:5)
    1085,  // 5A: ADC HL,DE (M:2 T:11 steps:8)
    1093,  // 5B: LD DE,(nn) (M:5 T:16 steps:13)
     989,  // 5C: NEG (M:1 T:4 steps:1)
    1031,  // 5D: RETI (M:3 T:10 steps:7)
    1106,  // 5E: IM 2 (M:1 T:4 steps:1)
    1107,  // 5F: LD A,R (M:2 T:5 steps:2)
    1109,  // 60: IN H,(C) (M:2 T:8 steps:5)
    1114,  // 61: OUT (C),H (M:2 T:8 steps:5)
    1119,  // 62: SBC HL,HL (M:2 T:11 steps:8)
    1127,  // 63: LD (nn),HL (M:5 T:16 steps:13)
     989,  // 64: NEG (M:1 T:4 steps:1)
    1031,  // 65: RETI (M:3 T:10 steps:7)
    1140,  // 66: IM 0 (M:1 T:4 steps:1)
    1141,  // 67: RRD (M:4 T:14 steps:11)
    1152,  // 68: IN L,(C) (M:2 T:8 steps:5)
    1157,  // 69: OUT (C),L (M:2 T:8 steps:5)
    1162,  // 6A: ADC HL,HL (M:2 T:11 steps:8)
    1170,  // 6B: LD HL,(nn) (M:5 T:16 steps:13)
     989,  // 6C: NEG (M:1 T:4 steps:1)
    1031,  // 6D: RETI (M:3 T:10 steps:7)
    1183,  // 6E: IM 0 (M:1 T:4 steps:1)
    1184,  // 6F: RLD (M:4 T:14 steps:11)
    1195,  // 70: IN (C) (M:2 T:8 steps:5)
    1200,  // 71: OUT (C),0 (M:2 T:8 steps:5)
    1205,  // 72: SBC HL,SP (M:2 T:11 steps:8)
    1213,  // 73: LD (nn),SP (M:5 T:16 steps:13)
     989,  // 74: NEG (M:1 T:4 steps:1)
    1031,  // 75: RETI (M:3 T:10 steps:7)
    1226,  // 76: IM 1 (M:1 T:4 steps:1)
     957,  // 77: ED NOP (M:1 T:4 steps:1)
    1227,  // 78: IN A,(C) (M:2 T:8 steps:5)
    1232,  // 79: OUT (C),A (M:2 T:8 steps:5)
    1237,  // 7A: ADC HL,SP (M:2 T:11 steps:8)
    1245,  // 7B: LD SP,(nn) (M:5 T:16 steps:13)
     989,  // 7C: NEG (M:1 T:4 steps:1)
    1031,  // 7D: RETI (M:3 T:10 steps:7)
    1258,  // 7E: IM 2 (M:1 T:4 steps:1)
     957,  // 7F: ED NOP (M:1 T:4 steps:1)
     957,  // 80: ED NOP (M:1 T:4 steps:1)
     957,  // 81: ED NOP (M:1 T:4 steps:1)
     957,  // 82: ED NOP (M:1 T:4 steps:1)
     957,  // 83: ED NOP (M:1 T:4 steps:1)
     957,  // 84: ED NOP (M:1 T:4 steps:1)
     957,  // 85: ED NOP (M:1 T:4 steps:1)
     957,  // 86: ED NOP (M:1 T:4 steps:1)
     957,  // 87: ED NOP (M:1 T:4 steps:1)
     957,  // 88: ED NOP (M:1 T:4 steps:1)
     957,  // 89: ED NOP (M:1 T:4 steps:1)
     957,  // 8A: ED NOP (M:1 T:4 steps:1)
     957,  // 8B: ED NOP (M:1 T:4 steps:1)
     957,  // 8C: ED NOP (M:1 T:4 steps:1)
     957,  // 8D: ED NOP (M:1 T:4 steps:1)
     957,  // 8E: ED NOP (M:1 T:4 steps:1)
     957,  // 8F: ED NOP (M:1 T:4 steps:1)
     957,  // 90: ED NOP (M:1 T:4 steps:1)
     957,  // 91: ED NOP (M:1 T:4 steps:1)
     957,  // 92: ED NOP (M:1 T:4 steps:1)
     957,  // 93: ED NOP (M:1 T:4 steps:1)
     957,  // 94: ED NOP (M:1 T:4 steps:1)
     957,  // 95: ED NOP (M:1 T:4 steps:1)
     957,  // 96: ED NOP (M:1 T:4 steps:1)
     957,  // 97: ED NOP (M:1 T:4 steps:1)
     957,  // 98: ED NOP (M:1 T:4 steps:1)
     957,  // 99: ED NOP (M:1 T:4 steps:1)
     957,  // 9A: ED NOP (M:1 T:4 steps:1)
     957,  // 9B: ED NOP (M:1 T:4 steps:1)
     957,  // 9C: ED NOP (M:1 T:4 steps:1)
     957,  // 9D: ED NOP (M:1 T:4 steps:1)
     957,  // 9E: ED NOP (M:1 T:4 steps:1)
     957,  // 9F: ED NOP (M:1 T:4 steps:1)
    1259,  // A0: LDI (M:4 T:12 steps:9)
    1268,  // A1: CPI (M:3 T:12 steps:9)
    1277,  // A2: INI (M:4 T:12 steps:9)
    1286,  // A3: OUTI (M:4 T:12 steps:9)
     957,  // A4: ED NOP (M:1 T:4 steps:1)
     957,  // A5: ED NOP (M:1 T:4 steps:1)
     957,  // A6: ED NOP (M:1 T:4 steps:1)
     957,  // A7: ED NOP (M:1 T:4 steps:1)
    1295,  // A8: LDD (M:4 T:12 steps:9)
    1304,  // A9: CPD (M:3 T:12 steps:9)
    1313,  // AA: IND (M:4 T:12 steps:9)
    1322,  // AB: OUTD (M:4 T:12 steps:9)
     957,  // AC: ED NOP (M:1 T:4 steps:1)
     957,  // AD: ED NOP (M:1 T:4 steps:1)
     957,  // AE: ED NOP (M:1 T:4 steps:1)
     957,  // AF: ED NOP (M:1 T:4 steps:1)
    1331,  // B0: LDIR (M:5 T:17 steps:14)
    1345,  // B1: CPIR (M:4 T:17 steps:14)
    1359,  // B2: INIR (M:5 T:17 steps:14)
    1373,  // B3: OTIR (M:5 T:17 steps:14)
     957,  // B4: ED NOP (M:1 T:4 steps:1)
     957,  // B5: ED NOP (M:1 T:4 steps:1)
     957,  // B6: ED NOP (M:1 T:4 steps:1)
     957,  // B7: ED NOP (M:1 T:4 steps:1)
    1387,  // B8: LDDR (M:5 T:17 steps:14)
    1401,  // B9: CPDR (M:4 T:17 steps:14)
    1415,  // BA: INDR (M:5 T:17 steps:14)
    1429,  // BB: OTDR (M:5 T:17 steps:14)
     957,  // BC: ED NOP (M:1 T:4 steps:1)
     957,  // BD: ED NOP (M:1 T:4 steps:1)
     957,  // BE: ED NOP (M:1 T:4 steps:1)
     957,  // BF: ED NOP (M:1 T:4 steps:1)
     957,  // C0: ED NOP (M:1 T:4 steps:1)
     957,  // C1: ED NOP (M:1 T:4 steps:1)
     957,  // C2: ED NOP (M:1 T:4 steps:1)
     957,  // C3: ED NOP (M:1 T:4 steps:1)
     957,  // C4: ED NOP (M:1 T:4 steps:1)
     957,  // C5: ED NOP (M:1 T:4 steps:1)
     957,  // C6: ED NOP (M:1 T:4 steps:1)
     957,  // C7: ED NOP (M:1 T:4 steps:1)
     957,  // C8: ED NOP (M:1 T:4 steps:1)
     957,  // C9: ED NOP (M:1 T:4 steps:1)
     957,  // CA: ED NOP (M:1 T:4 steps:1)
     957,  // CB: ED NOP (M:1 T:4 steps:1)
     957,  // CC: ED NOP (M:1 T:4 steps:1)
     957,  // CD: ED NOP (M:1 T:4 steps:1)
     957,  // CE: ED NOP (M:1 T:4 steps:1)
     957,  // CF: ED NOP (M:1 T:4 steps:1)
     957,  // D0: ED NOP (M:1 T:4 steps:1)
     957,  // D1: ED NOP (M:1 T:4 steps:1)
     957,  // D2: ED NOP (M:1 T:4 steps:1)
     957,  // D3: ED NOP (M:1 T:4 steps:1)
     957,  // D4: ED NOP (M:1 T:4 steps:1)
     957,  // D5: ED NOP (M:1 T:4 steps:1)
     957,  // D6: ED NOP (M:1 T:4 steps:1)
     957,  // D7: ED NOP (M:1 T:4 steps:1)
     957,  // D8: ED NOP (M:1 T:4 steps:1)
     957,  // D9: ED NOP (M:1 T:4 steps:1)
     957,  // DA: ED NOP (M:1 T:4 steps:1)
     957,  // DB: ED NOP (M:1 T:4 steps:1)
     957,  // DC: ED NOP (M:1 T:4 steps:1)
     957,  // DD: ED NOP (M:1 T:4 steps:1)
     957,  // DE: ED NOP (M:1 T:4 steps:1)
     957,  // DF: ED NOP (M:1 T:4 steps:1)
     957,  // E0: ED NOP (M:1 T:4 steps:1)
     957,  // E1: ED NOP (M:1 T:4 steps:1)
     957,  // E2: ED NOP (M:1 T:4 steps:1)
     957,  // E3: ED NOP (M:1 T:4 steps:1)
     957,  // E4: ED NOP (M:1 T:4 steps:1)
     957,  // E5: ED NOP (M:1 T:4 steps:1)
     957,  // E6: ED NOP (M:1 T:4 steps:1)
     957,  // E7: ED NOP (M:1 T:4 steps:1)
     957,  // E8: ED NOP (M:1 T:4 steps:1)
     957,  // E9: ED NOP (M:1 T:4 steps:1)
     957,  // EA: ED NOP (M:1 T:4 steps:1)
     957,  // EB: ED NOP (M:1 T:4 steps:1)
     957,  // EC: ED NOP (M:1 T:4 steps:1)
     957,  // ED: ED NOP (M:1 T:4 steps:1)
     957,  // EE: ED NOP (M:1 T:4 steps:1)
     957,  // EF: ED NOP (M:1 T:4 steps:1)
     957,  // F0: ED NOP (M:1 T:4 steps:1)
     957,  // F1: ED NOP (M:1 T:4 steps:1)
     957,  // F2: ED NOP (M:1 T:4 steps:1)
     957,  // F3: ED NOP (M:1 T:4 steps:1)
     957,  // F4: ED NOP (M:1 T:4 steps:1)
     957,  // F5: ED NOP (M:1 T:4 steps:1)
     957,  // F6: ED NOP (M:1 T:4 steps:1)
     957,  // F7: ED NOP (M:1 T:4 steps:1)
     957,  // F8: ED NOP (M:1 T:4 steps:1)
     957,  // F9: ED NOP (M:1 T:4 steps:1)
     957,  // FA: ED NOP (M:1 T:4 steps:1)
     957,  // FB: ED NOP (M:1 T:4 steps:1)
     957,  // FC: ED NOP (M:1 T:4 steps:1)
     957,  // FD: ED NOP (M:1 T:4 steps:1)
     957,  // FE: ED NOP (M:1 T:4 steps:1)
     957,  // FF: ED NOP (M:1 T:4 steps:1)
 };

static const uint16_t _z80_special_optable[_Z80_OPSTATE_NUM_SPECIAL_OPS] = {
    1443,  // 00: cb (M:1 T:4 steps:1)
    1444,  // 01: cbhl (M:3 T:11 steps:8)
    1452,  // 02: ddfdcb (M:6 T:18 steps:15)
    1467,  // 03: int_im0 (M:6 T:9 steps:6)
    1473,  // 04: int_im1 (M:7 T:16 steps:13)
    1486,  // 05: int_im2 (M:9 T:22 steps:19)
    1505,  // 06: nmi (M:5 T:14 steps:11)
 };

// initiate refresh cycle
static inline uint32_t _z80_refresh(z80_t* cpu, uint32_t pins) {
    pins = _z80_set_ab_x(pins, cpu->ir, Z80_MREQ|Z80_RFSH);
    cpu->r = (cpu->r & 0x80) | ((cpu->r + 1) & 0x7F);
    return pins;
}

// initiate a fetch machine cycle for regular (non-prefixed) instructions, or initiate interrupt handling
static inline uint32_t _z80_fetch(z80_t* cpu, uint32_t pins) {
    cpu->hlx_idx = 0;
    cpu->prefix_active = false;
    // shortcut no interrupts requested
    if (cpu->int_bits == 0) {
        cpu->step = 0xFFFF;
        return _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
    }
    else if (cpu->int_bits & Z80_NMI) {
        // non-maskable interrupt starts with a regular M1 machine cycle
        cpu->step = _z80_special_optable[_Z80_OPSTATE_SLOT_NMI];
        cpu->int_bits = 0;
        if (pins & Z80_HALT) {
            pins &= ~Z80_HALT;
            cpu->pc++;
        }
        // NOTE: PC is *not* incremented!
        return _z80_set_ab_x(pins, cpu->pc, Z80_M1|Z80_MREQ|Z80_RD);
    }
    else if (cpu->int_bits & Z80_INT) {
        if (cpu->iff1) {
            // maskable interrupts start with a special M1 machine cycle which
            // doesn't fetch the next opcode, but instead activate the
            // pins M1|IOQR to request a special byte which is handled differently
            // depending on interrupt mode
            cpu->step = _z80_special_optable[_Z80_OPSTATE_SLOT_INT_IM0 + cpu->im];
            cpu->int_bits = 0;
            if (pins & Z80_HALT) {
                pins &= ~Z80_HALT;
                cpu->pc++;
            }
            // NOTE: PC is not incremented, and no pins are activated here
            return pins;
        }
        else {
            // oops, maskable interrupt requested but disabled
            cpu->step = 0xFFFF;
            return _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
        }
    }
    else {
        _Z80_UNREACHABLE;
        return pins;
    }
}

static inline uint32_t _z80_fetch_cb(z80_t* cpu, uint32_t pins) {
    cpu->prefix_active = true;
    if (cpu->hlx_idx > 0) {
        // this is a DD+CB / FD+CB instruction, continue
        // execution on the special DDCB/FDCB decoder block which
        // loads the d-offset first and then the opcode in a
        // regular memory read machine cycle
        cpu->step = _z80_special_optable[_Z80_OPSTATE_SLOT_DDFDCB];
    }
    else {
        // this is a regular CB-prefixed instruction, continue
        // execution on a special fetch machine cycle which doesn't
        // handle DD/FD prefix and then branches either to the
        // special CB or CBHL decoder block
        cpu->step = 21; // => step 22: opcode fetch for CB prefixed instructions
        pins = _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
    }
    return pins;
}

static inline uint32_t _z80_fetch_dd(z80_t* cpu, uint32_t pins) {
    cpu->step = 2;   // => step 3: opcode fetch for DD/FD prefixed instructions
    cpu->hlx_idx = 1;
    cpu->prefix_active = true;
    return _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
}

static inline uint32_t _z80_fetch_fd(z80_t* cpu, uint32_t pins) {
    cpu->step = 2;   // => step 3: opcode fetch for DD/FD prefixed instructions
    cpu->hlx_idx = 2;
    cpu->prefix_active = true;
    return _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
}

static inline uint32_t _z80_fetch_ed(z80_t* cpu, uint32_t pins) {
    cpu->step = 24; // => step 25: opcode fetch for ED prefixed instructions
    cpu->hlx_idx = 0;
    cpu->prefix_active = true;
    return _z80_set_ab_x(pins, cpu->pc++, Z80_M1|Z80_MREQ|Z80_RD);
}

uint32_t z80_prefetch(z80_t* cpu, uint16_t new_pc) {
    cpu->pc = new_pc;
    // overlapped M1:T1 of the NOP instruction to initiate opcode fetch at new pc
    cpu->step = _z80_optable[0] + 1;
    return 0;
}

// pin helper macros
#define _sa(ab)             pins=_z80_set_ab(pins,ab)
#define _sax(ab,x)          pins=_z80_set_ab_x(pins,ab,x)
#define _sad(ab,d)          pins=_z80_set_ab_db(pins,ab,d)
#define _sadx(ab,d,x)       pins=_z80_set_ab_db_x(pins,ab,d,x)
#define _gd()               _z80_get_db(pins)

// high level helper macros
#define _skip(n)        cpu->step+=(n);
#define _fetch_dd()     pins=_z80_fetch_dd(cpu,pins);
#define _fetch_fd()     pins=_z80_fetch_fd(cpu,pins);
#define _fetch_ed()     pins=_z80_fetch_ed(cpu,pins);
#define _fetch_cb()     pins=_z80_fetch_cb(cpu,pins);
#define _mread(ab)      _sax(ab,Z80_MREQ|Z80_RD)
#define _mwrite(ab,d)   _sadx(ab,d,Z80_MREQ|Z80_WR)
#define _ioread(ab)     _sax(ab,Z80_IORQ|Z80_RD)
#define _iowrite(ab,d)  _sadx(ab,d,Z80_IORQ|Z80_WR)
#define _wait()         /* MODIFIED (md-speccy): nothing drives WAIT */
#define _cc_nz          (!(cpu->f&Z80_ZF))
#define _cc_z           (cpu->f&Z80_ZF)
#define _cc_nc          (!(cpu->f&Z80_CF))
#define _cc_c           (cpu->f&Z80_CF)
#define _cc_po          (!(cpu->f&Z80_PF))
#define _cc_pe          (cpu->f&Z80_PF)
#define _cc_p           (!(cpu->f&Z80_SF))
#define _cc_m           (cpu->f&Z80_SF)

/* MODIFIED (md-speccy): how many steps in a row, from this one, only pass
   the time. 0 for a step that does anything. */
static const uint8_t __not_in_flash("z80_idle") _z80_idle[1517] = {
  0,0,0,0,0,0,1,0,0,4,3,2,1,0,1,0,0,1,0,0,1,0,0,0,
  0,0,0,0,0,1,0,0,1,0,0,0,1,0,1,0,0,1,0,0,0,1,0,0,
  0,0,0,0,6,5,4,3,2,1,0,1,0,0,0,0,1,0,0,0,1,0,0,0,
  0,0,0,0,0,0,4,3,2,1,0,1,0,0,1,0,0,0,1,0,1,0,0,1,
  0,0,0,1,0,0,0,0,1,0,0,0,4,3,2,1,0,0,6,5,4,3,2,1,
  0,1,0,0,0,0,1,0,0,0,1,0,0,0,0,1,0,0,0,4,3,2,1,0,
  1,0,0,1,0,0,0,1,0,0,1,0,0,1,0,2,1,0,1,0,0,1,0,0,
  0,1,0,0,0,0,0,0,0,0,4,3,2,1,0,0,0,0,0,0,2,1,0,1,
  0,0,1,0,0,1,0,0,1,0,0,0,0,1,0,0,0,1,0,0,0,0,1,0,
  0,0,4,3,2,1,0,1,0,0,1,0,0,0,1,0,0,1,0,0,1,0,1,0,
  0,1,0,1,0,0,2,1,0,1,0,1,0,0,2,1,0,1,0,1,0,0,1,0,
  1,0,0,1,0,0,0,4,3,2,1,0,0,6,5,4,3,2,1,0,1,0,0,0,
  0,0,0,0,0,0,0,1,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,
  0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,
  0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,
  0,0,0,0,0,1,0,0,0,0,1,0,1,0,1,0,1,0,1,0,1,0,1,0,
  1,0,1,0,1,0,1,0,1,0,0,1,0,1,0,0,0,0,0,0,0,1,0,0,
  0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,
  0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,
  0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,
  0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,1,0,
  0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,1,
  0,0,1,0,0,2,1,0,2,1,0,1,0,2,1,0,2,1,0,1,0,1,0,0,
  0,2,1,0,2,1,0,1,0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,
  1,0,0,1,0,0,0,0,1,0,0,1,0,0,2,1,0,2,1,0,1,0,1,0,
  0,1,0,0,2,1,0,2,1,0,1,0,1,0,0,0,2,1,0,2,1,0,1,0,
  0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,1,0,
  0,1,0,0,1,0,1,0,0,1,0,0,2,1,0,2,1,0,1,0,2,1,0,2,
  1,0,1,0,1,0,0,0,2,1,0,2,1,0,1,0,0,1,0,0,1,0,0,0,
  0,1,0,0,1,0,0,0,1,0,0,2,1,0,0,0,1,0,0,1,0,0,2,1,
  0,2,1,0,1,0,0,1,0,0,0,2,1,0,2,1,0,1,0,0,1,0,0,1,
  0,0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,0,1,0,0,1,0,0,2,
  1,0,2,1,0,3,2,1,0,1,0,0,1,0,0,2,1,0,2,1,0,1,0,0,
  0,0,0,0,0,0,0,1,0,0,0,2,1,0,2,1,0,1,0,0,1,0,0,1,
  0,0,0,0,1,0,0,1,0,0,0,0,1,0,0,1,0,0,2,1,0,2,1,0,
  1,0,0,1,0,0,0,2,1,0,2,1,0,1,0,0,1,0,0,1,0,0,0,1,
  0,0,1,0,0,0,1,0,0,1,0,0,0,0,1,0,0,1,0,0,2,1,0,2,
  1,0,1,0,2,1,0,2,1,0,1,0,1,0,0,0,2,1,0,2,1,0,1,0,
  0,1,0,0,1,0,0,0,0,1,0,1,0,0,1,0,0,0,0,1,0,0,1,0,
  0,2,1,0,2,1,0,1,0,0,1,0,0,0,2,1,0,2,1,0,1,0,0,2,
  1,0,0,0,1,0,0,1,0,0,6,5,4,3,2,1,0,1,0,0,1,0,0,1,
  0,2,1,0,1,0,0,1,0,0,1,0,0,0,0,1,0,2,1,0,0,0,1,0,
  0,1,0,0,6,5,4,3,2,1,0,1,0,0,1,0,0,1,0,0,1,0,0,0,
  1,0,0,1,0,0,0,0,1,0,2,1,0,0,0,1,0,0,1,0,0,6,5,4,
  3,2,1,0,1,0,0,1,0,0,1,0,2,1,0,1,0,0,1,0,2,1,0,0,
  0,1,0,0,1,0,0,6,5,4,3,2,1,0,1,0,0,1,0,0,1,0,0,1,
  0,0,0,0,1,0,2,1,0,0,0,1,0,0,1,0,0,6,5,4,3,2,1,0,
  1,0,0,1,0,0,1,0,2,1,0,1,0,0,1,0,0,0,4,3,2,1,0,1,
  0,2,1,0,0,0,1,0,0,1,0,0,6,5,4,3,2,1,0,1,0,0,1,0,
  0,1,0,0,1,0,0,0,0,1,0,0,0,4,3,2,1,0,1,0,2,1,0,0,
  0,1,0,0,1,0,0,6,5,4,3,2,1,0,1,0,0,1,0,0,1,0,2,1,
  0,1,0,0,2,1,0,0,0,1,0,0,1,0,0,6,5,4,3,2,1,0,1,0,
  0,1,0,0,1,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,
  0,4,3,2,1,0,3,2,1,0,0,1,0,1,0,2,1,0,0,1,0,0,1,0,
  1,0,0,1,0,1,0,1,0,1,0,0,0,4,3,2,1,0,3,2,1,0,0,1,
  0,1,0,2,1,0,0,1,0,0,1,0,1,0,0,1,0,1,0,1,0,4,3,2,
  1,0,1,0,0,0,4,3,2,1,0,4,3,2,1,0,3,2,1,0,0,1,0,1,
  0,4,3,2,1,0,2,1,0,0,1,0,0,1,0,4,3,2,1,0,1,0,0,1,
  0,1,0,1,0,4,3,2,1,0,1,0,0,0,4,3,2,1,0,4,3,2,1,0,
  3,2,1,0,0,1,0,1,0,4,3,2,1,0,2,1,0,0,1,0,0,1,0,4,
  3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,3,2,1,0,0,2,
  1,0,1,0,0,0,0,0,0,0,0,0,0,0,3,2,1,0,2,1,0,1,0,0,
  0,0,0,3,2,1,0,2,1,0,2,1,0,0,1,0,0,0,0,0,3,2,1,0,
  2,1,0,1,0,
};
/* MODIFIED (md-speccy port): compiled -O2 (the file default is -Os) --
   the decoder is pure CPU-bound interpreter dispatch. */
#pragma GCC push_options
#pragma GCC optimize("O2")
/* MODIFIED (md-speccy): was z80_tick(), one tick a call. Runs ticks, with
   their memory accesses, until *left runs out or an instruction accesses a
   port, which is the caller's to answer before calling again. INT must not
   change while it runs.

   The steps are reached through a table of offsets rather than a switch:
   GCC turns a switch this size into a tree of compares in front of several
   tables, differently in each version. */
uint32_t __not_in_flash_func(z80_run)(z80_t* cpu, mem_t *mem, uint32_t pins, uint32_t *left) {
#define E(n) &&s_##n - &&s_0
    static const int16_t __not_in_flash("z80_steps") steps[] = {
#include "z80_steps.h"
    };
#undef E
#define S(n) s_##n:
    uint32_t n = *left;
next_tick:
    pins &= ~Z80_CTRL_PIN_MASK;
    goto *(&&s_0 + steps[cpu->step]);
    {
        //=== shared fetch machine cycle for non-DD/FD-prefixed ops
        // M1/T2: load opcode from data bus
        // Ih the Pico port we speed-up things a bit by
        // glueing the first three steps. Since this happens at every
        // instruction executed, the speed-up is almost 2x.
        S(0) _wait(); cpu->opcode = _gd(); cpu->step = 1;
        S(1) pins = _z80_refresh(cpu, pins); cpu->step = 2;
        S(2) {
            cpu->step = _z80_optable[cpu->opcode];
            // preload effective address for (HL) ops
            cpu->addr = cpu->hl;
        } goto step_next;
        //=== shared fetch machine cycle for DD/FD-prefixed ops
        // M1/T2: load opcode from data bus
        S(3) _wait(); cpu->opcode = _gd(); goto step_next;
        // M1/T3: refresh cycle
        S(4) pins = _z80_refresh(cpu, pins); goto step_next;
        // M1/T4: branch to instruction 'payload'
        S(5) {
            cpu->step = _z80_ddfd_optable[cpu->opcode];
            cpu->addr = cpu->hlx[cpu->hlx_idx].hl;
        } goto step_next;
        //=== optional d-loading cycle for (IX+d), (IY+d)
        //--- mread
        S(6) goto idle;
        S(7) _wait();_mread(cpu->pc++); goto step_next;
        S(8) cpu->addr += (int8_t)_gd(); cpu->wz = cpu->addr; goto step_next;
        //--- filler ticks
        S(9) goto idle;
        S(10) goto idle;
        S(11) goto idle;
        S(12) goto idle;
        S(13) {
            // branch to actual instruction
            cpu->step = _z80_optable[cpu->opcode];
        } goto step_next;
        //=== special case d-loading cycle for (IX+d),n where the immediate load
        //    is hidden in the d-cycle load
        //--- mread for d offset
        S(14) goto idle;
        S(15) _wait();_mread(cpu->pc++); goto step_next;
        S(16) cpu->addr += (int8_t)_gd(); cpu->wz = cpu->addr; goto step_next;
        //--- mread for n
        S(17) goto idle;
        S(18) _wait();_mread(cpu->pc++); goto step_next;
        S(19) cpu->dlatch=_gd(); goto step_next;
        //--- filler tick
        S(20) goto idle;
        S(21) {
            // branch to ld (hl),n and skip the original mread cycle for loading 'n'
            cpu->step = _z80_optable[cpu->opcode] + 3;
        } goto step_next;
        //=== special opcode fetch machine cycle for CB-prefixed instructions
        S(22) _wait(); cpu->opcode = _gd(); goto step_next_and_iterate;
        S(23) pins = _z80_refresh(cpu, pins); goto step_next_and_iterate;
        S(24) {
            if ((cpu->opcode & 7) == 6) {
                // this is a (HL) instruction
                cpu->addr = cpu->hl;
                cpu->step = _z80_special_optable[_Z80_OPSTATE_SLOT_CBHL];
            }
            else {
                cpu->step = _z80_special_optable[_Z80_OPSTATE_SLOT_CB];
            }
        } goto step_next_and_iterate;
        //=== special opcode fetch machine cycle for ED-prefixed instructions
        // M1/T2: load opcode from data bus
        S(25) _wait(); cpu->opcode = _gd(); goto step_next_and_iterate;
        // M1/T3: refresh cycle
        S(26) pins = _z80_refresh(cpu, pins); goto step_next_and_iterate;
        // M1/T4: branch to instruction 'payload'
        S(27) cpu->step = _z80_ed_optable[cpu->opcode]; goto step_next_and_iterate;
        //=== from here on code-generated
        
        //  00: NOP (M:1 T:4)
        // -- overlapped
        S(28) goto fetch_next;
        
        //  01: LD BC,nn (M:3 T:10)
        // -- mread
        S(29) goto idle;
        S(30) _wait();_mread(cpu->pc++);goto step_next;
        S(31) cpu->c=_gd();goto step_next;
        // -- mread
        S(32) goto idle;
        S(33) _wait();_mread(cpu->pc++);goto step_next;
        S(34) cpu->b=_gd();goto step_next;
        // -- overlapped
        S(35) goto fetch_next;
        
        //  02: LD (BC),A (M:2 T:7)
        // -- mwrite
        S(36) goto idle;
        S(37) _wait();_mwrite(cpu->bc,cpu->a);cpu->wzl=cpu->c+1;cpu->wzh=cpu->a;goto step_next;
        S(38) goto idle;
        // -- overlapped
        S(39) goto fetch_next;
        
        //  03: INC BC (M:2 T:6)
        // -- generic
        S(40) cpu->bc++;goto step_next;
        S(41) goto idle;
        // -- overlapped
        S(42) goto fetch_next;
        
        //  04: INC B (M:1 T:4)
        // -- overlapped
        S(43) cpu->b=_z80_inc8(cpu,cpu->b);goto fetch_next;
        
        //  05: DEC B (M:1 T:4)
        // -- overlapped
        S(44) cpu->b=_z80_dec8(cpu,cpu->b);goto fetch_next;
        
        //  06: LD B,n (M:2 T:7)
        // -- mread
        S(45) goto idle;
        S(46) _wait();_mread(cpu->pc++);goto step_next;
        S(47) cpu->b=_gd();goto step_next;
        // -- overlapped
        S(48) goto fetch_next;
        
        //  07: RLCA (M:1 T:4)
        // -- overlapped
        S(49) _z80_rlca(cpu);goto fetch_next;
        
        //  08: EX AF,AF' (M:1 T:4)
        // -- overlapped
        S(50) _z80_ex_af_af2(cpu);goto fetch_next;
        
        //  09: ADD HL,BC (M:2 T:11)
        // -- generic
        S(51) _z80_add16(cpu,cpu->bc);goto step_next;
        S(52) goto idle;
        S(53) goto idle;
        S(54) goto idle;
        S(55) goto idle;
        S(56) goto idle;
        S(57) goto idle;
        // -- overlapped
        S(58) goto fetch_next;
        
        //  0A: LD A,(BC) (M:2 T:7)
        // -- mread
        S(59) goto idle;
        S(60) _wait();_mread(cpu->bc);goto step_next;
        S(61) cpu->a=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(62) goto fetch_next;
        
        //  0B: DEC BC (M:2 T:6)
        // -- generic
        S(63) cpu->bc--;goto step_next;
        S(64) goto idle;
        // -- overlapped
        S(65) goto fetch_next;
        
        //  0C: INC C (M:1 T:4)
        // -- overlapped
        S(66) cpu->c=_z80_inc8(cpu,cpu->c);goto fetch_next;
        
        //  0D: DEC C (M:1 T:4)
        // -- overlapped
        S(67) cpu->c=_z80_dec8(cpu,cpu->c);goto fetch_next;
        
        //  0E: LD C,n (M:2 T:7)
        // -- mread
        S(68) goto idle;
        S(69) _wait();_mread(cpu->pc++);goto step_next;
        S(70) cpu->c=_gd();goto step_next;
        // -- overlapped
        S(71) goto fetch_next;
        
        //  0F: RRCA (M:1 T:4)
        // -- overlapped
        S(72) _z80_rrca(cpu);goto fetch_next;
        
        //  10: DJNZ d (M:4 T:13)
        // -- generic
        S(73) cpu->step = 74; // speedup
        // -- mread
        S(74) cpu->step = 75; // speedup
        S(75) _wait();_mread(cpu->pc++);goto step_next;
        S(76) cpu->dlatch=_gd();if(--cpu->b==0){_skip(5);};goto step_next;
        // -- generic
        S(77) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;
            // speedup
            cpu->step = 82; goto fetch_next;
        S(78) goto idle;
        S(79) goto idle;
        S(80) goto idle;
        S(81) goto idle;
        // -- overlapped
        S(82) goto fetch_next;
        
        //  11: LD DE,nn (M:3 T:10)
        // -- mread
        S(83) goto idle;
        S(84) _wait();_mread(cpu->pc++);goto step_next;
        S(85) cpu->e=_gd();goto step_next;
        // -- mread
        S(86) goto idle;
        S(87) _wait();_mread(cpu->pc++);goto step_next;
        S(88) cpu->d=_gd();goto step_next;
        // -- overlapped
        S(89) goto fetch_next;
        
        //  12: LD (DE),A (M:2 T:7)
        // -- mwrite
        S(90) goto idle;
        S(91) _wait();_mwrite(cpu->de,cpu->a);cpu->wzl=cpu->e+1;cpu->wzh=cpu->a;goto step_next;
        S(92) goto idle;
        // -- overlapped
        S(93) goto fetch_next;
        
        //  13: INC DE (M:2 T:6)
        // -- generic
        S(94) cpu->de++;goto step_next;
        S(95) goto idle;
        // -- overlapped
        S(96) goto fetch_next;
        
        //  14: INC D (M:1 T:4)
        // -- overlapped
        S(97) cpu->d=_z80_inc8(cpu,cpu->d);goto fetch_next;
        
        //  15: DEC D (M:1 T:4)
        // -- overlapped
        S(98) cpu->d=_z80_dec8(cpu,cpu->d);goto fetch_next;
        
        //  16: LD D,n (M:2 T:7)
        // -- mread
        S(99) goto idle;
        S(100) _wait();_mread(cpu->pc++);goto step_next;
        S(101) cpu->d=_gd();goto step_next;
        // -- overlapped
        S(102) goto fetch_next;
        
        //  17: RLA (M:1 T:4)
        // -- overlapped
        S(103) _z80_rla(cpu);goto fetch_next;
        
        //  18: JR d (M:3 T:12)
        // -- mread
        S(104) goto idle;
        S(105) _wait();_mread(cpu->pc++);goto step_next;
        S(106) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(107) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;goto step_next;
        S(108) goto idle;
        S(109) goto idle;
        S(110) goto idle;
        S(111) goto idle;
        // -- overlapped
        S(112) goto fetch_next;
        
        //  19: ADD HL,DE (M:2 T:11)
        // -- generic
        S(113) _z80_add16(cpu,cpu->de);goto step_next;
        S(114) goto idle;
        S(115) goto idle;
        S(116) goto idle;
        S(117) goto idle;
        S(118) goto idle;
        S(119) goto idle;
        // -- overlapped
        S(120) goto fetch_next;
        
        //  1A: LD A,(DE) (M:2 T:7)
        // -- mread
        S(121) goto idle;
        S(122) _wait();_mread(cpu->de);goto step_next;
        S(123) cpu->a=_gd();cpu->wz=cpu->de+1;goto step_next;
        // -- overlapped
        S(124) goto fetch_next;
        
        //  1B: DEC DE (M:2 T:6)
        // -- generic
        S(125) cpu->de--;goto step_next;
        S(126) goto idle;
        // -- overlapped
        S(127) goto fetch_next;
        
        //  1C: INC E (M:1 T:4)
        // -- overlapped
        S(128) cpu->e=_z80_inc8(cpu,cpu->e);goto fetch_next;
        
        //  1D: DEC E (M:1 T:4)
        // -- overlapped
        S(129) cpu->e=_z80_dec8(cpu,cpu->e);goto fetch_next;
        
        //  1E: LD E,n (M:2 T:7)
        // -- mread
        S(130) goto idle;
        S(131) _wait();_mread(cpu->pc++);goto step_next;
        S(132) cpu->e=_gd();goto step_next;
        // -- overlapped
        S(133) goto fetch_next;
        
        //  1F: RRA (M:1 T:4)
        // -- overlapped
        S(134) _z80_rra(cpu);goto fetch_next;
        
        //  20: JR NZ,d (M:3 T:12)
        // -- mread
        S(135) goto idle;
        S(136) _wait();_mread(cpu->pc++);goto step_next;
        S(137) cpu->dlatch=_gd();if(!(_cc_nz)){_skip(5);};goto step_next;
        // -- generic
        S(138) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;goto step_next;
        S(139) goto idle;
        S(140) goto idle;
        S(141) goto idle;
        S(142) goto idle;
        // -- overlapped
        S(143) goto fetch_next;
        
        //  21: LD HL,nn (M:3 T:10)
        // -- mread
        S(144) goto idle;
        S(145) _wait();_mread(cpu->pc++);goto step_next;
        S(146) cpu->hlx[cpu->hlx_idx].l=_gd();goto step_next;
        // -- mread
        S(147) goto idle;
        S(148) _wait();_mread(cpu->pc++);goto step_next;
        S(149) cpu->hlx[cpu->hlx_idx].h=_gd();goto step_next;
        // -- overlapped
        S(150) goto fetch_next;
        
        //  22: LD (nn),HL (M:5 T:16)
        // -- mread
        S(151) goto idle;
        S(152) _wait();_mread(cpu->pc++);goto step_next;
        S(153) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(154) goto idle;
        S(155) _wait();_mread(cpu->pc++);goto step_next;
        S(156) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(157) goto idle;
        S(158) _wait();_mwrite(cpu->wz++,cpu->hlx[cpu->hlx_idx].l);goto step_next;
        S(159) goto idle;
        // -- mwrite
        S(160) goto idle;
        S(161) _wait();_mwrite(cpu->wz,cpu->hlx[cpu->hlx_idx].h);goto step_next;
        S(162) goto idle;
        // -- overlapped
        S(163) goto fetch_next;
        
        //  23: INC HL (M:2 T:6)
        // -- generic
        S(164) cpu->hlx[cpu->hlx_idx].hl++;goto step_next;
        S(165) goto idle;
        // -- overlapped
        S(166) goto fetch_next;
        
        //  24: INC H (M:1 T:4)
        // -- overlapped
        S(167) cpu->hlx[cpu->hlx_idx].h=_z80_inc8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  25: DEC H (M:1 T:4)
        // -- overlapped
        S(168) cpu->hlx[cpu->hlx_idx].h=_z80_dec8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  26: LD H,n (M:2 T:7)
        // -- mread
        S(169) goto idle;
        S(170) _wait();_mread(cpu->pc++);goto step_next;
        S(171) cpu->hlx[cpu->hlx_idx].h=_gd();goto step_next;
        // -- overlapped
        S(172) goto fetch_next;
        
        //  27: DAA (M:1 T:4)
        // -- overlapped
        S(173) _z80_daa(cpu);goto fetch_next;
        
        //  28: JR Z,d (M:3 T:12)
        // -- mread
        S(174) cpu->step = 175; // Speedup
        S(175) _wait();_mread(cpu->pc++);goto step_next;
        S(176) cpu->dlatch=_gd();if(!(_cc_z)){_skip(5);};goto step_next;
        // -- generic
        S(177) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;
            // Speedup
            cpu->step = 182; goto fetch_next;
        S(178) goto idle;
        S(179) goto idle;
        S(180) goto idle;
        S(181) goto idle;
        // -- overlapped
        S(182) goto fetch_next;
        
        //  29: ADD HL,HL (M:2 T:11)
        // -- generic
        S(183) _z80_add16(cpu,cpu->hlx[cpu->hlx_idx].hl);goto step_next;
        S(184) cpu->step = 185;
        S(185) cpu->step = 186;
        S(186) cpu->step = 187;
        S(187) cpu->step = 188;
        S(188) goto idle;
        S(189) goto idle;
        // -- overlapped
        S(190) goto fetch_next;
        
        //  2A: LD HL,(nn) (M:5 T:16)
        // -- mread
        S(191) goto idle;
        S(192) _wait();_mread(cpu->pc++);goto step_next;
        S(193) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(194) goto idle;
        S(195) _wait();_mread(cpu->pc++);goto step_next;
        S(196) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(197) goto idle;
        S(198) _wait();_mread(cpu->wz++);goto step_next;
        S(199) cpu->hlx[cpu->hlx_idx].l=_gd();goto step_next;
        // -- mread
        S(200) goto idle;
        S(201) _wait();_mread(cpu->wz);goto step_next;
        S(202) cpu->hlx[cpu->hlx_idx].h=_gd();goto step_next;
        // -- overlapped
        S(203) goto fetch_next;
        
        //  2B: DEC HL (M:2 T:6)
        // -- generic
        S(204) cpu->hlx[cpu->hlx_idx].hl--;goto step_next;
        S(205) goto idle;
        // -- overlapped
        S(206) goto fetch_next;
        
        //  2C: INC L (M:1 T:4)
        // -- overlapped
        S(207) cpu->hlx[cpu->hlx_idx].l=_z80_inc8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  2D: DEC L (M:1 T:4)
        // -- overlapped
        S(208) cpu->hlx[cpu->hlx_idx].l=_z80_dec8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  2E: LD L,n (M:2 T:7)
        // -- mread
        S(209) goto idle;
        S(210) _wait();_mread(cpu->pc++);goto step_next;
        S(211) cpu->hlx[cpu->hlx_idx].l=_gd();goto step_next;
        // -- overlapped
        S(212) goto fetch_next;
        
        //  2F: CPL (M:1 T:4)
        // -- overlapped
        S(213) _z80_cpl(cpu);goto fetch_next;
        
        //  30: JR NC,d (M:3 T:12)
        // -- mread
        S(214) goto idle;
        S(215) _wait();_mread(cpu->pc++);goto step_next;
        S(216) cpu->dlatch=_gd();if(!(_cc_nc)){_skip(5);};goto step_next;
        // -- generic
        S(217) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;goto step_next;
        S(218) goto idle;
        S(219) goto idle;
        S(220) goto idle;
        S(221) goto idle;
        // -- overlapped
        S(222) goto fetch_next;
        
        //  31: LD SP,nn (M:3 T:10)
        // -- mread
        S(223) goto idle;
        S(224) _wait();_mread(cpu->pc++);goto step_next;
        S(225) cpu->spl=_gd();goto step_next;
        // -- mread
        S(226) goto idle;
        S(227) _wait();_mread(cpu->pc++);goto step_next;
        S(228) cpu->sph=_gd();goto step_next;
        // -- overlapped
        S(229) goto fetch_next;
        
        //  32: LD (nn),A (M:4 T:13)
        // -- mread
        S(230) goto idle;
        S(231) _wait();_mread(cpu->pc++);goto step_next;
        S(232) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(233) goto idle;
        S(234) _wait();_mread(cpu->pc++);goto step_next;
        S(235) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(236) goto idle;
        S(237) _wait();_mwrite(cpu->wz++,cpu->a);cpu->wzh=cpu->a;goto step_next;
        S(238) goto idle;
        // -- overlapped
        S(239) goto fetch_next;
        
        //  33: INC SP (M:2 T:6)
        // -- generic
        S(240) cpu->sp++;goto step_next;
        S(241) goto idle;
        // -- overlapped
        S(242) goto fetch_next;
        
        //  34: INC (HL) (M:3 T:11)
        // -- mread
        S(243) goto idle;
        S(244) _wait();_mread(cpu->addr);goto step_next;
        S(245) cpu->dlatch=_gd();cpu->dlatch=_z80_inc8(cpu,cpu->dlatch);goto step_next;
        S(246) goto idle;
        // -- mwrite
        S(247) goto idle;
        S(248) _wait();_mwrite(cpu->addr,cpu->dlatch);goto step_next;
        S(249) goto idle;
        // -- overlapped
        S(250) goto fetch_next;
        
        //  35: DEC (HL) (M:3 T:11)
        // -- mread
        S(251) goto idle;
        S(252) _wait();_mread(cpu->addr);goto step_next;
        S(253) cpu->dlatch=_gd();cpu->dlatch=_z80_dec8(cpu,cpu->dlatch);goto step_next;
        S(254) goto idle;
        // -- mwrite
        S(255) goto idle;
        S(256) _wait();_mwrite(cpu->addr,cpu->dlatch);goto step_next;
        S(257) goto idle;
        // -- overlapped
        S(258) goto fetch_next;
        
        //  36: LD (HL),n (M:3 T:10)
        // -- mread
        S(259) goto idle;
        S(260) _wait();_mread(cpu->pc++);goto step_next;
        S(261) cpu->dlatch=_gd();goto step_next;
        // -- mwrite
        S(262) goto idle;
        S(263) _wait();_mwrite(cpu->addr,cpu->dlatch);goto step_next;
        S(264) goto idle;
        // -- overlapped
        S(265) goto fetch_next;
        
        //  37: SCF (M:1 T:4)
        // -- overlapped
        S(266) _z80_scf(cpu);goto fetch_next;
        
        //  38: JR C,d (M:3 T:12)
        // -- mread
        S(267) goto idle;
        S(268) _wait();_mread(cpu->pc++);goto step_next;
        S(269) cpu->dlatch=_gd();if(!(_cc_c)){_skip(5);};goto step_next;
        // -- generic
        S(270) cpu->pc+=(int8_t)cpu->dlatch;cpu->wz=cpu->pc;goto step_next;
        S(271) goto idle;
        S(272) goto idle;
        S(273) goto idle;
        S(274) goto idle;
        // -- overlapped
        S(275) goto fetch_next;
        
        //  39: ADD HL,SP (M:2 T:11)
        // -- generic
        S(276) _z80_add16(cpu,cpu->sp);goto step_next;
        S(277) goto idle;
        S(278) goto idle;
        S(279) goto idle;
        S(280) goto idle;
        S(281) goto idle;
        S(282) goto idle;
        // -- overlapped
        S(283) goto fetch_next;
        
        //  3A: LD A,(nn) (M:4 T:13)
        // -- mread
        S(284) goto idle;
        S(285) _wait();_mread(cpu->pc++);goto step_next;
        S(286) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(287) cpu->step = 288; // Speedup
        S(288) _wait();_mread(cpu->pc++);goto step_next;
        S(289) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(290) cpu->step = 291; // Speedup
        S(291) _wait();_mread(cpu->wz++);goto step_next;
        S(292) cpu->a=_gd();goto step_next;
        // -- overlapped
        S(293) goto fetch_next;
        
        //  3B: DEC SP (M:2 T:6)
        // -- generic
        S(294) cpu->sp--;goto step_next;
        S(295) goto idle;
        // -- overlapped
        S(296) goto fetch_next;
        
        //  3C: INC A (M:1 T:4)
        // -- overlapped
        S(297) cpu->a=_z80_inc8(cpu,cpu->a);goto fetch_next;
        
        //  3D: DEC A (M:1 T:4)
        // -- overlapped
        S(298) cpu->a=_z80_dec8(cpu,cpu->a);goto fetch_next;
        
        //  3E: LD A,n (M:2 T:7)
        // -- mread
        S(299) goto idle;
        S(300) _wait();_mread(cpu->pc++);goto step_next;
        S(301) cpu->a=_gd();goto step_next;
        // -- overlapped
        S(302) goto fetch_next;
        
        //  3F: CCF (M:1 T:4)
        // -- overlapped
        S(303) _z80_ccf(cpu);goto fetch_next;
        
        //  40: LD B,B (M:1 T:4)
        // -- overlapped
        S(304) cpu->b=cpu->b;goto fetch_next;
        
        //  41: LD B,C (M:1 T:4)
        // -- overlapped
        S(305) cpu->b=cpu->c;goto fetch_next;
        
        //  42: LD B,D (M:1 T:4)
        // -- overlapped
        S(306) cpu->b=cpu->d;goto fetch_next;
        
        //  43: LD B,E (M:1 T:4)
        // -- overlapped
        S(307) cpu->b=cpu->e;goto fetch_next;
        
        //  44: LD B,H (M:1 T:4)
        // -- overlapped
        S(308) cpu->b=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  45: LD B,L (M:1 T:4)
        // -- overlapped
        S(309) cpu->b=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  46: LD B,(HL) (M:2 T:7)
        // -- mread
        S(310) goto idle;
        S(311) _wait();_mread(cpu->addr);goto step_next;
        S(312) cpu->b=_gd();goto step_next;
        // -- overlapped
        S(313) goto fetch_next;
        
        //  47: LD B,A (M:1 T:4)
        // -- overlapped
        S(314) cpu->b=cpu->a;goto fetch_next;
        
        //  48: LD C,B (M:1 T:4)
        // -- overlapped
        S(315) cpu->c=cpu->b;goto fetch_next;
        
        //  49: LD C,C (M:1 T:4)
        // -- overlapped
        S(316) cpu->c=cpu->c;goto fetch_next;
        
        //  4A: LD C,D (M:1 T:4)
        // -- overlapped
        S(317) cpu->c=cpu->d;goto fetch_next;
        
        //  4B: LD C,E (M:1 T:4)
        // -- overlapped
        S(318) cpu->c=cpu->e;goto fetch_next;
        
        //  4C: LD C,H (M:1 T:4)
        // -- overlapped
        S(319) cpu->c=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  4D: LD C,L (M:1 T:4)
        // -- overlapped
        S(320) cpu->c=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  4E: LD C,(HL) (M:2 T:7)
        // -- mread
        S(321) goto idle;
        S(322) _wait();_mread(cpu->addr);goto step_next;
        S(323) cpu->c=_gd();goto step_next;
        // -- overlapped
        S(324) goto fetch_next;
        
        //  4F: LD C,A (M:1 T:4)
        // -- overlapped
        S(325) cpu->c=cpu->a;goto fetch_next;
        
        //  50: LD D,B (M:1 T:4)
        // -- overlapped
        S(326) cpu->d=cpu->b;goto fetch_next;
        
        //  51: LD D,C (M:1 T:4)
        // -- overlapped
        S(327) cpu->d=cpu->c;goto fetch_next;
        
        //  52: LD D,D (M:1 T:4)
        // -- overlapped
        S(328) cpu->d=cpu->d;goto fetch_next;
        
        //  53: LD D,E (M:1 T:4)
        // -- overlapped
        S(329) cpu->d=cpu->e;goto fetch_next;
        
        //  54: LD D,H (M:1 T:4)
        // -- overlapped
        S(330) cpu->d=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  55: LD D,L (M:1 T:4)
        // -- overlapped
        S(331) cpu->d=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  56: LD D,(HL) (M:2 T:7)
        // -- mread
        S(332) goto idle;
        S(333) _wait();_mread(cpu->addr);goto step_next;
        S(334) cpu->d=_gd();goto step_next;
        // -- overlapped
        S(335) goto fetch_next;
        
        //  57: LD D,A (M:1 T:4)
        // -- overlapped
        S(336) cpu->d=cpu->a;goto fetch_next;
        
        //  58: LD E,B (M:1 T:4)
        // -- overlapped
        S(337) cpu->e=cpu->b;goto fetch_next;
        
        //  59: LD E,C (M:1 T:4)
        // -- overlapped
        S(338) cpu->e=cpu->c;goto fetch_next;
        
        //  5A: LD E,D (M:1 T:4)
        // -- overlapped
        S(339) cpu->e=cpu->d;goto fetch_next;
        
        //  5B: LD E,E (M:1 T:4)
        // -- overlapped
        S(340) cpu->e=cpu->e;goto fetch_next;
        
        //  5C: LD E,H (M:1 T:4)
        // -- overlapped
        S(341) cpu->e=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  5D: LD E,L (M:1 T:4)
        // -- overlapped
        S(342) cpu->e=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  5E: LD E,(HL) (M:2 T:7)
        // -- mread
        S(343) goto idle;
        S(344) _wait();_mread(cpu->addr);goto step_next;
        S(345) cpu->e=_gd();goto step_next;
        // -- overlapped
        S(346) goto fetch_next;
        
        //  5F: LD E,A (M:1 T:4)
        // -- overlapped
        S(347) cpu->e=cpu->a;goto fetch_next;
        
        //  60: LD H,B (M:1 T:4)
        // -- overlapped
        S(348) cpu->hlx[cpu->hlx_idx].h=cpu->b;goto fetch_next;
        
        //  61: LD H,C (M:1 T:4)
        // -- overlapped
        S(349) cpu->hlx[cpu->hlx_idx].h=cpu->c;goto fetch_next;
        
        //  62: LD H,D (M:1 T:4)
        // -- overlapped
        S(350) cpu->hlx[cpu->hlx_idx].h=cpu->d;goto fetch_next;
        
        //  63: LD H,E (M:1 T:4)
        // -- overlapped
        S(351) cpu->hlx[cpu->hlx_idx].h=cpu->e;goto fetch_next;
        
        //  64: LD H,H (M:1 T:4)
        // -- overlapped
        S(352) cpu->hlx[cpu->hlx_idx].h=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  65: LD H,L (M:1 T:4)
        // -- overlapped
        S(353) cpu->hlx[cpu->hlx_idx].h=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  66: LD H,(HL) (M:2 T:7)
        // -- mread
        S(354) goto idle;
        S(355) _wait();_mread(cpu->addr);goto step_next;
        S(356) cpu->h=_gd();goto step_next;
        // -- overlapped
        S(357) goto fetch_next;
        
        //  67: LD H,A (M:1 T:4)
        // -- overlapped
        S(358) cpu->hlx[cpu->hlx_idx].h=cpu->a;goto fetch_next;
        
        //  68: LD L,B (M:1 T:4)
        // -- overlapped
        S(359) cpu->hlx[cpu->hlx_idx].l=cpu->b;goto fetch_next;
        
        //  69: LD L,C (M:1 T:4)
        // -- overlapped
        S(360) cpu->hlx[cpu->hlx_idx].l=cpu->c;goto fetch_next;
        
        //  6A: LD L,D (M:1 T:4)
        // -- overlapped
        S(361) cpu->hlx[cpu->hlx_idx].l=cpu->d;goto fetch_next;
        
        //  6B: LD L,E (M:1 T:4)
        // -- overlapped
        S(362) cpu->hlx[cpu->hlx_idx].l=cpu->e;goto fetch_next;
        
        //  6C: LD L,H (M:1 T:4)
        // -- overlapped
        S(363) cpu->hlx[cpu->hlx_idx].l=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  6D: LD L,L (M:1 T:4)
        // -- overlapped
        S(364) cpu->hlx[cpu->hlx_idx].l=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  6E: LD L,(HL) (M:2 T:7)
        // -- mread
        S(365) goto idle;
        S(366) _wait();_mread(cpu->addr);goto step_next;
        S(367) cpu->l=_gd();goto step_next;
        // -- overlapped
        S(368) goto fetch_next;
        
        //  6F: LD L,A (M:1 T:4)
        // -- overlapped
        S(369) cpu->hlx[cpu->hlx_idx].l=cpu->a;goto fetch_next;
        
        //  70: LD (HL),B (M:2 T:7)
        // -- mwrite
        S(370) goto idle;
        S(371) _wait();_mwrite(cpu->addr,cpu->b);goto step_next;
        S(372) goto idle;
        // -- overlapped
        S(373) goto fetch_next;
        
        //  71: LD (HL),C (M:2 T:7)
        // -- mwrite
        S(374) goto idle;
        S(375) _wait();_mwrite(cpu->addr,cpu->c);goto step_next;
        S(376) goto idle;
        // -- overlapped
        S(377) goto fetch_next;
        
        //  72: LD (HL),D (M:2 T:7)
        // -- mwrite
        S(378) goto idle;
        S(379) _wait();_mwrite(cpu->addr,cpu->d);goto step_next;
        S(380) goto idle;
        // -- overlapped
        S(381) goto fetch_next;
        
        //  73: LD (HL),E (M:2 T:7)
        // -- mwrite
        S(382) goto idle;
        S(383) _wait();_mwrite(cpu->addr,cpu->e);goto step_next;
        S(384) goto idle;
        // -- overlapped
        S(385) goto fetch_next;
        
        //  74: LD (HL),H (M:2 T:7)
        // -- mwrite
        S(386) goto idle;
        S(387) _wait();_mwrite(cpu->addr,cpu->h);goto step_next;
        S(388) goto idle;
        // -- overlapped
        S(389) goto fetch_next;
        
        //  75: LD (HL),L (M:2 T:7)
        // -- mwrite
        S(390) goto idle;
        S(391) _wait();_mwrite(cpu->addr,cpu->l);goto step_next;
        S(392) goto idle;
        // -- overlapped
        S(393) goto fetch_next;
        
        //  76: HALT (M:1 T:4)
        // -- overlapped
        S(394) pins=_z80_halt(cpu,pins);goto fetch_next;
        
        //  77: LD (HL),A (M:2 T:7)
        // -- mwrite
        S(395) goto idle;
        S(396) _wait();_mwrite(cpu->addr,cpu->a);goto step_next;
        S(397) goto idle;
        // -- overlapped
        S(398) goto fetch_next;
        
        //  78: LD A,B (M:1 T:4)
        // -- overlapped
        S(399) cpu->a=cpu->b;goto fetch_next;
        
        //  79: LD A,C (M:1 T:4)
        // -- overlapped
        S(400) cpu->a=cpu->c;goto fetch_next;
        
        //  7A: LD A,D (M:1 T:4)
        // -- overlapped
        S(401) cpu->a=cpu->d;goto fetch_next;
        
        //  7B: LD A,E (M:1 T:4)
        // -- overlapped
        S(402) cpu->a=cpu->e;goto fetch_next;
        
        //  7C: LD A,H (M:1 T:4)
        // -- overlapped
        S(403) cpu->a=cpu->hlx[cpu->hlx_idx].h;goto fetch_next;
        
        //  7D: LD A,L (M:1 T:4)
        // -- overlapped
        S(404) cpu->a=cpu->hlx[cpu->hlx_idx].l;goto fetch_next;
        
        //  7E: LD A,(HL) (M:2 T:7)
        // -- mread
        S(405) goto idle;
        S(406) _wait();_mread(cpu->addr);goto step_next;
        S(407) cpu->a=_gd();goto step_next;
        // -- overlapped
        S(408) goto fetch_next;
        
        //  7F: LD A,A (M:1 T:4)
        // -- overlapped
        S(409) cpu->a=cpu->a;goto fetch_next;
        
        //  80: ADD B (M:1 T:4)
        // -- overlapped
        S(410) _z80_add8(cpu,cpu->b);goto fetch_next;
        
        //  81: ADD C (M:1 T:4)
        // -- overlapped
        S(411) _z80_add8(cpu,cpu->c);goto fetch_next;
        
        //  82: ADD D (M:1 T:4)
        // -- overlapped
        S(412) _z80_add8(cpu,cpu->d);goto fetch_next;
        
        //  83: ADD E (M:1 T:4)
        // -- overlapped
        S(413) _z80_add8(cpu,cpu->e);goto fetch_next;
        
        //  84: ADD H (M:1 T:4)
        // -- overlapped
        S(414) _z80_add8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  85: ADD L (M:1 T:4)
        // -- overlapped
        S(415) _z80_add8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  86: ADD (HL) (M:2 T:7)
        // -- mread
        S(416) goto idle;
        S(417) _wait();_mread(cpu->addr);goto step_next;
        S(418) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(419) _z80_add8(cpu,cpu->dlatch);goto fetch_next;
        
        //  87: ADD A (M:1 T:4)
        // -- overlapped
        S(420) _z80_add8(cpu,cpu->a);goto fetch_next;
        
        //  88: ADC B (M:1 T:4)
        // -- overlapped
        S(421) _z80_adc8(cpu,cpu->b);goto fetch_next;
        
        //  89: ADC C (M:1 T:4)
        // -- overlapped
        S(422) _z80_adc8(cpu,cpu->c);goto fetch_next;
        
        //  8A: ADC D (M:1 T:4)
        // -- overlapped
        S(423) _z80_adc8(cpu,cpu->d);goto fetch_next;
        
        //  8B: ADC E (M:1 T:4)
        // -- overlapped
        S(424) _z80_adc8(cpu,cpu->e);goto fetch_next;
        
        //  8C: ADC H (M:1 T:4)
        // -- overlapped
        S(425) _z80_adc8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  8D: ADC L (M:1 T:4)
        // -- overlapped
        S(426) _z80_adc8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  8E: ADC (HL) (M:2 T:7)
        // -- mread
        S(427) goto idle;
        S(428) _wait();_mread(cpu->addr);goto step_next;
        S(429) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(430) _z80_adc8(cpu,cpu->dlatch);goto fetch_next;
        
        //  8F: ADC A (M:1 T:4)
        // -- overlapped
        S(431) _z80_adc8(cpu,cpu->a);goto fetch_next;
        
        //  90: SUB B (M:1 T:4)
        // -- overlapped
        S(432) _z80_sub8(cpu,cpu->b);goto fetch_next;
        
        //  91: SUB C (M:1 T:4)
        // -- overlapped
        S(433) _z80_sub8(cpu,cpu->c);goto fetch_next;
        
        //  92: SUB D (M:1 T:4)
        // -- overlapped
        S(434) _z80_sub8(cpu,cpu->d);goto fetch_next;
        
        //  93: SUB E (M:1 T:4)
        // -- overlapped
        S(435) _z80_sub8(cpu,cpu->e);goto fetch_next;
        
        //  94: SUB H (M:1 T:4)
        // -- overlapped
        S(436) _z80_sub8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  95: SUB L (M:1 T:4)
        // -- overlapped
        S(437) _z80_sub8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  96: SUB (HL) (M:2 T:7)
        // -- mread
        S(438) goto idle;
        S(439) _wait();_mread(cpu->addr);goto step_next;
        S(440) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(441) _z80_sub8(cpu,cpu->dlatch);goto fetch_next;
        
        //  97: SUB A (M:1 T:4)
        // -- overlapped
        S(442) _z80_sub8(cpu,cpu->a);goto fetch_next;
        
        //  98: SBC B (M:1 T:4)
        // -- overlapped
        S(443) _z80_sbc8(cpu,cpu->b);goto fetch_next;
        
        //  99: SBC C (M:1 T:4)
        // -- overlapped
        S(444) _z80_sbc8(cpu,cpu->c);goto fetch_next;
        
        //  9A: SBC D (M:1 T:4)
        // -- overlapped
        S(445) _z80_sbc8(cpu,cpu->d);goto fetch_next;
        
        //  9B: SBC E (M:1 T:4)
        // -- overlapped
        S(446) _z80_sbc8(cpu,cpu->e);goto fetch_next;
        
        //  9C: SBC H (M:1 T:4)
        // -- overlapped
        S(447) _z80_sbc8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  9D: SBC L (M:1 T:4)
        // -- overlapped
        S(448) _z80_sbc8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  9E: SBC (HL) (M:2 T:7)
        // -- mread
        S(449) goto idle;
        S(450) _wait();_mread(cpu->addr);goto step_next;
        S(451) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(452) _z80_sbc8(cpu,cpu->dlatch);goto fetch_next;
        
        //  9F: SBC A (M:1 T:4)
        // -- overlapped
        S(453) _z80_sbc8(cpu,cpu->a);goto fetch_next;
        
        //  A0: AND B (M:1 T:4)
        // -- overlapped
        S(454) _z80_and8(cpu,cpu->b);goto fetch_next;
        
        //  A1: AND C (M:1 T:4)
        // -- overlapped
        S(455) _z80_and8(cpu,cpu->c);goto fetch_next;
        
        //  A2: AND D (M:1 T:4)
        // -- overlapped
        S(456) _z80_and8(cpu,cpu->d);goto fetch_next;
        
        //  A3: AND E (M:1 T:4)
        // -- overlapped
        S(457) _z80_and8(cpu,cpu->e);goto fetch_next;
        
        //  A4: AND H (M:1 T:4)
        // -- overlapped
        S(458) _z80_and8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  A5: AND L (M:1 T:4)
        // -- overlapped
        S(459) _z80_and8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  A6: AND (HL) (M:2 T:7)
        // -- mread
        S(460) goto idle;
        S(461) _wait();_mread(cpu->addr);goto step_next;
        S(462) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(463) _z80_and8(cpu,cpu->dlatch);goto fetch_next;
        
        //  A7: AND A (M:1 T:4)
        // -- overlapped
        S(464) _z80_and8(cpu,cpu->a);goto fetch_next;
        
        //  A8: XOR B (M:1 T:4)
        // -- overlapped
        S(465) _z80_xor8(cpu,cpu->b);goto fetch_next;
        
        //  A9: XOR C (M:1 T:4)
        // -- overlapped
        S(466) _z80_xor8(cpu,cpu->c);goto fetch_next;
        
        //  AA: XOR D (M:1 T:4)
        // -- overlapped
        S(467) _z80_xor8(cpu,cpu->d);goto fetch_next;
        
        //  AB: XOR E (M:1 T:4)
        // -- overlapped
        S(468) _z80_xor8(cpu,cpu->e);goto fetch_next;
        
        //  AC: XOR H (M:1 T:4)
        // -- overlapped
        S(469) _z80_xor8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  AD: XOR L (M:1 T:4)
        // -- overlapped
        S(470) _z80_xor8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  AE: XOR (HL) (M:2 T:7)
        // -- mread
        S(471) goto idle;
        S(472) _wait();_mread(cpu->addr);goto step_next;
        S(473) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(474) _z80_xor8(cpu,cpu->dlatch);goto fetch_next;
        
        //  AF: XOR A (M:1 T:4)
        // -- overlapped
        S(475) _z80_xor8(cpu,cpu->a);goto fetch_next;
        
        //  B0: OR B (M:1 T:4)
        // -- overlapped
        S(476) _z80_or8(cpu,cpu->b);goto fetch_next;
        
        //  B1: OR C (M:1 T:4)
        // -- overlapped
        S(477) _z80_or8(cpu,cpu->c);goto fetch_next;
        
        //  B2: OR D (M:1 T:4)
        // -- overlapped
        S(478) _z80_or8(cpu,cpu->d);goto fetch_next;
        
        //  B3: OR E (M:1 T:4)
        // -- overlapped
        S(479) _z80_or8(cpu,cpu->e);goto fetch_next;
        
        //  B4: OR H (M:1 T:4)
        // -- overlapped
        S(480) _z80_or8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  B5: OR L (M:1 T:4)
        // -- overlapped
        S(481) _z80_or8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  B6: OR (HL) (M:2 T:7)
        // -- mread
        S(482) goto idle;
        S(483) _wait();_mread(cpu->addr);goto step_next;
        S(484) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(485) _z80_or8(cpu,cpu->dlatch);goto fetch_next;
        
        //  B7: OR A (M:1 T:4)
        // -- overlapped
        S(486) _z80_or8(cpu,cpu->a);goto fetch_next;
        
        //  B8: CP B (M:1 T:4)
        // -- overlapped
        S(487) _z80_cp8(cpu,cpu->b);goto fetch_next;
        
        //  B9: CP C (M:1 T:4)
        // -- overlapped
        S(488) _z80_cp8(cpu,cpu->c);goto fetch_next;
        
        //  BA: CP D (M:1 T:4)
        // -- overlapped
        S(489) _z80_cp8(cpu,cpu->d);goto fetch_next;
        
        //  BB: CP E (M:1 T:4)
        // -- overlapped
        S(490) _z80_cp8(cpu,cpu->e);goto fetch_next;
        
        //  BC: CP H (M:1 T:4)
        // -- overlapped
        S(491) _z80_cp8(cpu,cpu->hlx[cpu->hlx_idx].h);goto fetch_next;
        
        //  BD: CP L (M:1 T:4)
        // -- overlapped
        S(492) _z80_cp8(cpu,cpu->hlx[cpu->hlx_idx].l);goto fetch_next;
        
        //  BE: CP (HL) (M:2 T:7)
        // -- mread
        S(493) cpu->step = 494; // Speedup
        S(494) _wait();_mread(cpu->addr);goto step_next;
        S(495) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(496) _z80_cp8(cpu,cpu->dlatch);goto fetch_next;
        
        //  BF: CP A (M:1 T:4)
        // -- overlapped
        S(497) _z80_cp8(cpu,cpu->a);goto fetch_next;
        
        //  C0: RET NZ (M:4 T:11)
        // -- generic
        S(498) if(!_cc_nz){_skip(6);};goto step_next;
        // -- mread
        S(499) goto idle;
        S(500) _wait();_mread(cpu->sp++);goto step_next;
        S(501) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(502) goto idle;
        S(503) _wait();_mread(cpu->sp++);goto step_next;
        S(504) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(505) goto fetch_next;
        
        //  C1: POP BC (M:3 T:10)
        // -- mread
        S(506) goto idle;
        S(507) _wait();_mread(cpu->sp++);goto step_next;
        S(508) cpu->c=_gd();goto step_next;
        // -- mread
        S(509) goto idle;
        S(510) _wait();_mread(cpu->sp++);goto step_next;
        S(511) cpu->b=_gd();goto step_next;
        // -- overlapped
        S(512) goto fetch_next;
        
        //  C2: JP NZ,nn (M:3 T:10)
        // -- mread
        S(513) goto idle;
        S(514) _wait();_mread(cpu->pc++);goto step_next;
        S(515) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(516) goto idle;
        S(517) _wait();_mread(cpu->pc++);goto step_next;
        S(518) cpu->wzh=_gd();if(_cc_nz){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(519) goto fetch_next;
        
        //  C3: JP nn (M:3 T:10)
        // -- mread
        S(520) goto idle;
        S(521) _wait();_mread(cpu->pc++);goto step_next;
        S(522) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(523) goto idle;
        S(524) _wait();_mread(cpu->pc++);goto step_next;
        S(525) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(526) goto fetch_next;
        
        //  C4: CALL NZ,nn (M:6 T:17)
        // -- mread
        S(527) goto idle;
        S(528) _wait();_mread(cpu->pc++);goto step_next;
        S(529) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(530) goto idle;
        S(531) _wait();_mread(cpu->pc++);goto step_next;
        S(532) cpu->wzh=_gd();if (!_cc_nz){_skip(7);};goto step_next;
        // -- generic
        S(533) goto idle;
        // -- mwrite
        S(534) goto idle;
        S(535) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(536) goto idle;
        // -- mwrite
        S(537) goto idle;
        S(538) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(539) goto idle;
        // -- overlapped
        S(540) goto fetch_next;
        
        //  C5: PUSH BC (M:4 T:11)
        // -- generic
        S(541) goto idle;
        // -- mwrite
        S(542) goto idle;
        S(543) _wait();_mwrite(--cpu->sp,cpu->b);goto step_next;
        S(544) goto idle;
        // -- mwrite
        S(545) goto idle;
        S(546) _wait();_mwrite(--cpu->sp,cpu->c);goto step_next;
        S(547) goto idle;
        // -- overlapped
        S(548) goto fetch_next;
        
        //  C6: ADD n (M:2 T:7)
        // -- mread
        S(549) goto idle;
        S(550) _wait();_mread(cpu->pc++);goto step_next;
        S(551) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(552) _z80_add8(cpu,cpu->dlatch);goto fetch_next;
        
        //  C7: RST 0h (M:4 T:11)
        // -- generic
        S(553) goto idle;
        // -- mwrite
        S(554) goto idle;
        S(555) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(556) goto idle;
        // -- mwrite
        S(557) goto idle;
        S(558) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x00;cpu->pc=cpu->wz;goto step_next;
        S(559) goto idle;
        // -- overlapped
        S(560) goto fetch_next;
        
        //  C8: RET Z (M:4 T:11)
        // -- generic
        S(561) if(!_cc_z){_skip(6);};goto step_next;
        // -- mread
        S(562) goto idle;
        S(563) _wait();_mread(cpu->sp++);goto step_next;
        S(564) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(565) goto idle;
        S(566) _wait();_mread(cpu->sp++);goto step_next;
        S(567) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(568) goto fetch_next;
        
        //  C9: RET (M:3 T:10)
        // -- mread
        S(569) goto idle;
        S(570) _wait();_mread(cpu->sp++);goto step_next;
        S(571) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(572) goto idle;
        S(573) _wait();_mread(cpu->sp++);goto step_next;
        S(574) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(575) goto fetch_next;
        
        //  CA: JP Z,nn (M:3 T:10)
        // -- mread
        S(576) goto idle;
        S(577) _wait();_mread(cpu->pc++);goto step_next;
        S(578) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(579) goto idle;
        S(580) _wait();_mread(cpu->pc++);goto step_next;
        S(581) cpu->wzh=_gd();if(_cc_z){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(582) goto fetch_next;
        
        //  CB: CB prefix (M:1 T:4)
        // -- overlapped
        S(583) _fetch_cb();goto step_next;
        
        //  CC: CALL Z,nn (M:6 T:17)
        // -- mread
        S(584) goto idle;
        S(585) _wait();_mread(cpu->pc++);goto step_next;
        S(586) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(587) goto idle;
        S(588) _wait();_mread(cpu->pc++);goto step_next;
        S(589) cpu->wzh=_gd();if (!_cc_z){_skip(7);};goto step_next;
        // -- generic
        S(590) goto idle;
        // -- mwrite
        S(591) goto idle;
        S(592) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(593) goto idle;
        // -- mwrite
        S(594) goto idle;
        S(595) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(596) goto idle;
        // -- overlapped
        S(597) goto fetch_next;
        
        //  CD: CALL nn (M:5 T:17)
        // -- mread
        S(598) goto idle;
        S(599) _wait();_mread(cpu->pc++);goto step_next;
        S(600) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(601) goto idle;
        S(602) _wait();_mread(cpu->pc++);goto step_next;
        S(603) cpu->wzh=_gd();goto step_next;
        S(604) goto idle;
        // -- mwrite
        S(605) goto idle;
        S(606) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(607) goto idle;
        // -- mwrite
        S(608) goto idle;
        S(609) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(610) goto idle;
        // -- overlapped
        S(611) goto fetch_next;
        
        //  CE: ADC n (M:2 T:7)
        // -- mread
        S(612) goto idle;
        S(613) _wait();_mread(cpu->pc++);goto step_next;
        S(614) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(615) _z80_adc8(cpu,cpu->dlatch);goto fetch_next;
        
        //  CF: RST 8h (M:4 T:11)
        // -- generic
        S(616) goto idle;
        // -- mwrite
        S(617) goto idle;
        S(618) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(619) goto idle;
        // -- mwrite
        S(620) goto idle;
        S(621) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x08;cpu->pc=cpu->wz;goto step_next;
        S(622) goto idle;
        // -- overlapped
        S(623) goto fetch_next;
        
        //  D0: RET NC (M:4 T:11)
        // -- generic
        S(624) if(!_cc_nc){_skip(6);};goto step_next;
        // -- mread
        S(625) goto idle;
        S(626) _wait();_mread(cpu->sp++);goto step_next;
        S(627) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(628) goto idle;
        S(629) _wait();_mread(cpu->sp++);goto step_next;
        S(630) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(631) goto fetch_next;
        
        //  D1: POP DE (M:3 T:10)
        // -- mread
        S(632) goto idle;
        S(633) _wait();_mread(cpu->sp++);goto step_next;
        S(634) cpu->e=_gd();goto step_next;
        // -- mread
        S(635) goto idle;
        S(636) _wait();_mread(cpu->sp++);goto step_next;
        S(637) cpu->d=_gd();goto step_next;
        // -- overlapped
        S(638) goto fetch_next;
        
        //  D2: JP NC,nn (M:3 T:10)
        // -- mread
        S(639) goto idle;
        S(640) _wait();_mread(cpu->pc++);goto step_next;
        S(641) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(642) goto idle;
        S(643) _wait();_mread(cpu->pc++);goto step_next;
        S(644) cpu->wzh=_gd();if(_cc_nc){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(645) goto fetch_next;
        
        //  D3: OUT (n),A (M:3 T:11)
        // -- mread
        S(646) goto idle;
        S(647) _wait();_mread(cpu->pc++);goto step_next;
        S(648) cpu->wzl=_gd();cpu->wzh=cpu->a;goto step_next;
        // -- iowrite
        S(649) goto idle;
        S(650) _iowrite(cpu->wz,cpu->a);goto step_next;
        S(651) _wait();cpu->wzl++;goto step_next;
        S(652) goto idle;
        // -- overlapped
        S(653) goto fetch_next;
        
        //  D4: CALL NC,nn (M:6 T:17)
        // -- mread
        S(654) goto idle;
        S(655) _wait();_mread(cpu->pc++);goto step_next;
        S(656) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(657) goto idle;
        S(658) _wait();_mread(cpu->pc++);goto step_next;
        S(659) cpu->wzh=_gd();if (!_cc_nc){_skip(7);};goto step_next;
        // -- generic
        S(660) goto idle;
        // -- mwrite
        S(661) goto idle;
        S(662) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(663) goto idle;
        // -- mwrite
        S(664) goto idle;
        S(665) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(666) goto idle;
        // -- overlapped
        S(667) goto fetch_next;
        
        //  D5: PUSH DE (M:4 T:11)
        // -- generic
        S(668) goto idle;
        // -- mwrite
        S(669) goto idle;
        S(670) _wait();_mwrite(--cpu->sp,cpu->d);goto step_next;
        S(671) goto idle;
        // -- mwrite
        S(672) goto idle;
        S(673) _wait();_mwrite(--cpu->sp,cpu->e);goto step_next;
        S(674) goto idle;
        // -- overlapped
        S(675) goto fetch_next;
        
        //  D6: SUB n (M:2 T:7)
        // -- mread
        S(676) goto idle;
        S(677) _wait();_mread(cpu->pc++);goto step_next;
        S(678) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(679) _z80_sub8(cpu,cpu->dlatch);goto fetch_next;
        
        //  D7: RST 10h (M:4 T:11)
        // -- generic
        S(680) goto idle;
        // -- mwrite
        S(681) goto idle;
        S(682) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(683) goto idle;
        // -- mwrite
        S(684) goto idle;
        S(685) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x10;cpu->pc=cpu->wz;goto step_next;
        S(686) goto idle;
        // -- overlapped
        S(687) goto fetch_next;
        
        //  D8: RET C (M:4 T:11)
        // -- generic
        S(688) if(!_cc_c){_skip(6);};goto step_next;
        // -- mread
        S(689) goto idle;
        S(690) _wait();_mread(cpu->sp++);goto step_next;
        S(691) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(692) goto idle;
        S(693) _wait();_mread(cpu->sp++);goto step_next;
        S(694) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(695) goto fetch_next;
        
        //  D9: EXX (M:1 T:4)
        // -- overlapped
        S(696) _z80_exx(cpu);goto fetch_next;
        
        //  DA: JP C,nn (M:3 T:10)
        // -- mread
        S(697) goto idle;
        S(698) _wait();_mread(cpu->pc++);goto step_next;
        S(699) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(700) goto idle;
        S(701) _wait();_mread(cpu->pc++);goto step_next;
        S(702) cpu->wzh=_gd();if(_cc_c){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(703) goto fetch_next;
        
        //  DB: IN A,(n) (M:3 T:11)
        // -- mread
        S(704) goto idle;
        S(705) _wait();_mread(cpu->pc++);goto step_next;
        S(706) cpu->wzl=_gd();cpu->wzh=cpu->a;goto step_next;
        // -- ioread
        S(707) goto idle;
        S(708) goto idle;
        S(709) _wait();_ioread(cpu->wz++);goto step_next;
        S(710) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(711) cpu->a=cpu->dlatch;goto fetch_next;
        
        //  DC: CALL C,nn (M:6 T:17)
        // -- mread
        S(712) goto idle;
        S(713) _wait();_mread(cpu->pc++);goto step_next;
        S(714) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(715) goto idle;
        S(716) _wait();_mread(cpu->pc++);goto step_next;
        S(717) cpu->wzh=_gd();if (!_cc_c){_skip(7);};goto step_next;
        // -- generic
        S(718) goto idle;
        // -- mwrite
        S(719) goto idle;
        S(720) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(721) goto idle;
        // -- mwrite
        S(722) goto idle;
        S(723) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(724) goto idle;
        // -- overlapped
        S(725) goto fetch_next;
        
        //  DD: DD prefix (M:1 T:4)
        // -- overlapped
        S(726) _fetch_dd();goto step_next;
        
        //  DE: SBC n (M:2 T:7)
        // -- mread
        S(727) goto idle;
        S(728) _wait();_mread(cpu->pc++);goto step_next;
        S(729) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(730) _z80_sbc8(cpu,cpu->dlatch);goto fetch_next;
        
        //  DF: RST 18h (M:4 T:11)
        // -- generic
        S(731) goto idle;
        // -- mwrite
        S(732) goto idle;
        S(733) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(734) goto idle;
        // -- mwrite
        S(735) goto idle;
        S(736) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x18;cpu->pc=cpu->wz;goto step_next;
        S(737) goto idle;
        // -- overlapped
        S(738) goto fetch_next;
        
        //  E0: RET PO (M:4 T:11)
        // -- generic
        S(739) if(!_cc_po){_skip(6);};goto step_next;
        // -- mread
        S(740) goto idle;
        S(741) _wait();_mread(cpu->sp++);goto step_next;
        S(742) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(743) goto idle;
        S(744) _wait();_mread(cpu->sp++);goto step_next;
        S(745) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(746) goto fetch_next;
        
        //  E1: POP HL (M:3 T:10)
        // -- mread
        S(747) goto idle;
        S(748) _wait();_mread(cpu->sp++);goto step_next;
        S(749) cpu->hlx[cpu->hlx_idx].l=_gd();goto step_next;
        // -- mread
        S(750) goto idle;
        S(751) _wait();_mread(cpu->sp++);goto step_next;
        S(752) cpu->hlx[cpu->hlx_idx].h=_gd();goto step_next;
        // -- overlapped
        S(753) goto fetch_next;
        
        //  E2: JP PO,nn (M:3 T:10)
        // -- mread
        S(754) goto idle;
        S(755) _wait();_mread(cpu->pc++);goto step_next;
        S(756) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(757) goto idle;
        S(758) _wait();_mread(cpu->pc++);goto step_next;
        S(759) cpu->wzh=_gd();if(_cc_po){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(760) goto fetch_next;
        
        //  E3: EX (SP),HL (M:5 T:19)
        // -- mread
        S(761) goto idle;
        S(762) _wait();_mread(cpu->sp);goto step_next;
        S(763) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(764) goto idle;
        S(765) _wait();_mread(cpu->sp+1);goto step_next;
        S(766) cpu->wzh=_gd();goto step_next;
        S(767) goto idle;
        // -- mwrite
        S(768) goto idle;
        S(769) _wait();_mwrite(cpu->sp+1,cpu->hlx[cpu->hlx_idx].h);goto step_next;
        S(770) goto idle;
        // -- mwrite
        S(771) goto idle;
        S(772) _wait();_mwrite(cpu->sp,cpu->hlx[cpu->hlx_idx].l);cpu->hlx[cpu->hlx_idx].hl=cpu->wz;goto step_next;
        S(773) goto idle;
        S(774) goto idle;
        S(775) goto idle;
        // -- overlapped
        S(776) goto fetch_next;
        
        //  E4: CALL PO,nn (M:6 T:17)
        // -- mread
        S(777) goto idle;
        S(778) _wait();_mread(cpu->pc++);goto step_next;
        S(779) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(780) goto idle;
        S(781) _wait();_mread(cpu->pc++);goto step_next;
        S(782) cpu->wzh=_gd();if (!_cc_po){_skip(7);};goto step_next;
        // -- generic
        S(783) goto idle;
        // -- mwrite
        S(784) goto idle;
        S(785) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(786) goto idle;
        // -- mwrite
        S(787) goto idle;
        S(788) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(789) goto idle;
        // -- overlapped
        S(790) goto fetch_next;
        
        //  E5: PUSH HL (M:4 T:11)
        // -- generic
        S(791) cpu->step = 792; // Speedup
        // -- mwrite
        S(792) cpu->step = 793; // Speedup
        S(793) _wait();_mwrite(--cpu->sp,cpu->hlx[cpu->hlx_idx].h);goto step_next;
        S(794) cpu->step = 795; // Speedup
        // -- mwrite
        S(795) cpu->step = 796; // Speedup
        S(796) _wait();_mwrite(--cpu->sp,cpu->hlx[cpu->hlx_idx].l);goto step_next_and_iterate;
        S(797) cpu->step = 789; // Speedup
        // -- overlapped
        S(798) goto fetch_next;
        
        //  E6: AND n (M:2 T:7)
        // -- mread
        S(799) goto idle;
        S(800) _wait();_mread(cpu->pc++);goto step_next;
        S(801) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(802) _z80_and8(cpu,cpu->dlatch);goto fetch_next;
        
        //  E7: RST 20h (M:4 T:11)
        // -- generic
        S(803) goto idle;
        // -- mwrite
        S(804) goto idle;
        S(805) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(806) goto idle;
        // -- mwrite
        S(807) goto idle;
        S(808) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x20;cpu->pc=cpu->wz;goto step_next;
        S(809) goto idle;
        // -- overlapped
        S(810) goto fetch_next;
        
        //  E8: RET PE (M:4 T:11)
        // -- generic
        S(811) if(!_cc_pe){_skip(6);};goto step_next;
        // -- mread
        S(812) goto idle;
        S(813) _wait();_mread(cpu->sp++);goto step_next;
        S(814) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(815) goto idle;
        S(816) _wait();_mread(cpu->sp++);goto step_next;
        S(817) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(818) goto fetch_next;
        
        //  E9: JP HL (M:1 T:4)
        // -- overlapped
        S(819) cpu->pc=cpu->hlx[cpu->hlx_idx].hl;goto fetch_next;
        
        //  EA: JP PE,nn (M:3 T:10)
        // -- mread
        S(820) goto idle;
        S(821) _wait();_mread(cpu->pc++);goto step_next;
        S(822) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(823) goto idle;
        S(824) _wait();_mread(cpu->pc++);goto step_next;
        S(825) cpu->wzh=_gd();if(_cc_pe){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(826) goto fetch_next;
        
        //  EB: EX DE,HL (M:1 T:4)
        // -- overlapped
        S(827) _z80_ex_de_hl(cpu);goto fetch_next;
        
        //  EC: CALL PE,nn (M:6 T:17)
        // -- mread
        S(828) goto idle;
        S(829) _wait();_mread(cpu->pc++);goto step_next;
        S(830) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(831) goto idle;
        S(832) _wait();_mread(cpu->pc++);goto step_next;
        S(833) cpu->wzh=_gd();if (!_cc_pe){_skip(7);};goto step_next;
        // -- generic
        S(834) goto idle;
        // -- mwrite
        S(835) goto idle;
        S(836) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(837) goto idle;
        // -- mwrite
        S(838) goto idle;
        S(839) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(840) goto idle;
        // -- overlapped
        S(841) goto fetch_next;
        
        //  ED: ED prefix (M:1 T:4)
        // -- overlapped
        S(842) _fetch_ed();goto step_next;
        
        //  EE: XOR n (M:2 T:7)
        // -- mread
        S(843) goto idle;
        S(844) _wait();_mread(cpu->pc++);goto step_next;
        S(845) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(846) _z80_xor8(cpu,cpu->dlatch);goto fetch_next;
        
        //  EF: RST 28h (M:4 T:11)
        // -- generic
        S(847) goto idle;
        // -- mwrite
        S(848) goto idle;
        S(849) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(850) goto idle;
        // -- mwrite
        S(851) goto idle;
        S(852) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x28;cpu->pc=cpu->wz;goto step_next;
        S(853) goto idle;
        // -- overlapped
        S(854) goto fetch_next;
        
        //  F0: RET P (M:4 T:11)
        // -- generic
        S(855) if(!_cc_p){_skip(6);};goto step_next;
        // -- mread
        S(856) goto idle;
        S(857) _wait();_mread(cpu->sp++);goto step_next;
        S(858) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(859) goto idle;
        S(860) _wait();_mread(cpu->sp++);goto step_next;
        S(861) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(862) goto fetch_next;
        
        //  F1: POP AF (M:3 T:10)
        // -- mread
        S(863) goto idle;
        S(864) _wait();_mread(cpu->sp++);goto step_next;
        S(865) cpu->f=_gd();goto step_next;
        // -- mread
        S(866) goto idle;
        S(867) _wait();_mread(cpu->sp++);goto step_next;
        S(868) cpu->a=_gd();goto step_next;
        // -- overlapped
        S(869) goto fetch_next;
        
        //  F2: JP P,nn (M:3 T:10)
        // -- mread
        S(870) goto idle;
        S(871) _wait();_mread(cpu->pc++);goto step_next;
        S(872) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(873) goto idle;
        S(874) _wait();_mread(cpu->pc++);goto step_next;
        S(875) cpu->wzh=_gd();if(_cc_p){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(876) goto fetch_next;
        
        //  F3: DI (M:1 T:4)
        // -- overlapped
        S(877) cpu->iff1=cpu->iff2=false;goto fetch_next;
        
        //  F4: CALL P,nn (M:6 T:17)
        // -- mread
        S(878) goto idle;
        S(879) _wait();_mread(cpu->pc++);goto step_next;
        S(880) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(881) goto idle;
        S(882) _wait();_mread(cpu->pc++);goto step_next;
        S(883) cpu->wzh=_gd();if (!_cc_p){_skip(7);};goto step_next;
        // -- generic
        S(884) goto idle;
        // -- mwrite
        S(885) goto idle;
        S(886) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(887) goto idle;
        // -- mwrite
        S(888) goto idle;
        S(889) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(890) goto idle;
        // -- overlapped
        S(891) goto fetch_next;
        
        //  F5: PUSH AF (M:4 T:11)
        // -- generic
        S(892) goto idle;
        // -- mwrite
        S(893) goto idle;
        S(894) _wait();_mwrite(--cpu->sp,cpu->a);goto step_next;
        S(895) goto idle;
        // -- mwrite
        S(896) goto idle;
        S(897) _wait();_mwrite(--cpu->sp,cpu->f);goto step_next;
        S(898) goto idle;
        // -- overlapped
        S(899) goto fetch_next;
        
        //  F6: OR n (M:2 T:7)
        // -- mread
        S(900) goto idle;
        S(901) _wait();_mread(cpu->pc++);goto step_next;
        S(902) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(903) _z80_or8(cpu,cpu->dlatch);goto fetch_next;
        
        //  F7: RST 30h (M:4 T:11)
        // -- generic
        S(904) goto idle;
        // -- mwrite
        S(905) goto idle;
        S(906) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(907) goto idle;
        // -- mwrite
        S(908) goto idle;
        S(909) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x30;cpu->pc=cpu->wz;goto step_next;
        S(910) goto idle;
        // -- overlapped
        S(911) goto fetch_next;
        
        //  F8: RET M (M:4 T:11)
        // -- generic
        S(912) if(!_cc_m){_skip(6);};goto step_next;
        // -- mread
        S(913) goto idle;
        S(914) _wait();_mread(cpu->sp++);goto step_next;
        S(915) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(916) goto idle;
        S(917) _wait();_mread(cpu->sp++);goto step_next;
        S(918) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(919) goto fetch_next;
        
        //  F9: LD SP,HL (M:2 T:6)
        // -- generic
        S(920) cpu->sp=cpu->hlx[cpu->hlx_idx].hl;goto step_next;
        S(921) goto idle;
        // -- overlapped
        S(922) goto fetch_next;
        
        //  FA: JP M,nn (M:3 T:10)
        // -- mread
        S(923) goto idle;
        S(924) _wait();_mread(cpu->pc++);goto step_next;
        S(925) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(926) goto idle;
        S(927) _wait();_mread(cpu->pc++);goto step_next;
        S(928) cpu->wzh=_gd();if(_cc_m){cpu->pc=cpu->wz;};goto step_next;
        // -- overlapped
        S(929) goto fetch_next;
        
        //  FB: EI (M:1 T:4)
        // -- overlapped
        S(930) cpu->iff1=cpu->iff2=false;pins=_z80_fetch(cpu,pins);cpu->iff1=cpu->iff2=true;goto step_next;
        
        //  FC: CALL M,nn (M:6 T:17)
        // -- mread
        S(931) goto idle;
        S(932) _wait();_mread(cpu->pc++);goto step_next;
        S(933) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(934) goto idle;
        S(935) _wait();_mread(cpu->pc++);goto step_next;
        S(936) cpu->wzh=_gd();if (!_cc_m){_skip(7);};goto step_next;
        // -- generic
        S(937) goto idle;
        // -- mwrite
        S(938) goto idle;
        S(939) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(940) goto idle;
        // -- mwrite
        S(941) goto idle;
        S(942) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->pc=cpu->wz;goto step_next;
        S(943) goto idle;
        // -- overlapped
        S(944) goto fetch_next;
        
        //  FD: FD prefix (M:1 T:4)
        // -- overlapped
        S(945) _fetch_fd();goto step_next;
        
        //  FE: CP n (M:2 T:7)
        // -- mread
        S(946) goto idle;
        S(947) _wait();_mread(cpu->pc++);goto step_next;
        S(948) cpu->dlatch=_gd();goto step_next;
        // -- overlapped
        S(949) _z80_cp8(cpu,cpu->dlatch);goto fetch_next;
        
        //  FF: RST 38h (M:4 T:11)
        // -- generic
        S(950) goto idle;
        // -- mwrite
        S(951) goto idle;
        S(952) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(953) goto idle;
        // -- mwrite
        S(954) goto idle;
        S(955) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=0x38;cpu->pc=cpu->wz;goto step_next;
        S(956) goto idle;
        // -- overlapped
        S(957) goto fetch_next;
        
        // ED 00: ED NOP (M:1 T:4)
        // -- overlapped
        S(958) goto fetch_next;
        
        // ED 40: IN B,(C) (M:2 T:8)
        // -- ioread
        S(959) goto idle;
        S(960) goto idle;
        S(961) _wait();_ioread(cpu->bc);goto step_next;
        S(962) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(963) cpu->b=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 41: OUT (C),B (M:2 T:8)
        // -- iowrite
        S(964) goto idle;
        S(965) _iowrite(cpu->bc,cpu->b);goto step_next;
        S(966) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(967) goto idle;
        // -- overlapped
        S(968) goto fetch_next;
        
        // ED 42: SBC HL,BC (M:2 T:11)
        // -- generic
        S(969) _z80_sbc16(cpu,cpu->bc);goto step_next;
        S(970) goto idle;
        S(971) goto idle;
        S(972) goto idle;
        S(973) goto idle;
        S(974) goto idle;
        S(975) goto idle;
        // -- overlapped
        S(976) goto fetch_next;
        
        // ED 43: LD (nn),BC (M:5 T:16)
        // -- mread
        S(977) goto idle;
        S(978) _wait();_mread(cpu->pc++);goto step_next;
        S(979) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(980) goto idle;
        S(981) _wait();_mread(cpu->pc++);goto step_next;
        S(982) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(983) goto idle;
        S(984) _wait();_mwrite(cpu->wz++,cpu->c);goto step_next;
        S(985) goto idle;
        // -- mwrite
        S(986) goto idle;
        S(987) _wait();_mwrite(cpu->wz,cpu->b);goto step_next;
        S(988) goto idle;
        // -- overlapped
        S(989) goto fetch_next;
        
        // ED 44: NEG (M:1 T:4)
        // -- overlapped
        S(990) _z80_neg8(cpu);goto fetch_next;
        
        // ED 45: RETN (M:3 T:10)
        // -- mread
        S(991) goto idle;
        S(992) _wait();_mread(cpu->sp++);goto step_next;
        S(993) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(994) goto idle;
        S(995) _wait();_mread(cpu->sp++);goto step_next;
        S(996) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(997) pins=_z80_fetch(cpu,pins);cpu->iff1=cpu->iff2;goto step_next;
        
        // ED 46: IM 0 (M:1 T:4)
        // -- overlapped
        S(998) cpu->im=0;goto fetch_next;
        
        // ED 47: LD I,A (M:2 T:5)
        // -- generic
        S(999) goto idle;
        // -- overlapped
        S(1000) cpu->i=cpu->a;goto fetch_next;
        
        // ED 48: IN C,(C) (M:2 T:8)
        // -- ioread
        S(1001) goto idle;
        S(1002) goto idle;
        S(1003) _wait();_ioread(cpu->bc);goto step_next;
        S(1004) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1005) cpu->c=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 49: OUT (C),C (M:2 T:8)
        // -- iowrite
        S(1006) goto idle;
        S(1007) _iowrite(cpu->bc,cpu->c);goto step_next;
        S(1008) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1009) goto idle;
        // -- overlapped
        S(1010) goto fetch_next;
        
        // ED 4A: ADC HL,BC (M:2 T:11)
        // -- generic
        S(1011) _z80_adc16(cpu,cpu->bc);goto step_next;
        S(1012) goto idle;
        S(1013) goto idle;
        S(1014) goto idle;
        S(1015) goto idle;
        S(1016) goto idle;
        S(1017) goto idle;
        // -- overlapped
        S(1018) goto fetch_next;
        
        // ED 4B: LD BC,(nn) (M:5 T:16)
        // -- mread
        S(1019) goto idle;
        S(1020) _wait();_mread(cpu->pc++);goto step_next;
        S(1021) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1022) goto idle;
        S(1023) _wait();_mread(cpu->pc++);goto step_next;
        S(1024) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(1025) goto idle;
        S(1026) _wait();_mread(cpu->wz++);goto step_next;
        S(1027) cpu->c=_gd();goto step_next;
        // -- mread
        S(1028) goto idle;
        S(1029) _wait();_mread(cpu->wz);goto step_next;
        S(1030) cpu->b=_gd();goto step_next;
        // -- overlapped
        S(1031) goto fetch_next;
        
        // ED 4D: RETI (M:3 T:10)
        // -- mread
        S(1032) goto idle;
        S(1033) _wait();_mread(cpu->sp++);goto step_next;
        S(1034) cpu->wzl=_gd();pins|=Z80_RETI;goto step_next;
        // -- mread
        S(1035) goto idle;
        S(1036) _wait();_mread(cpu->sp++);goto step_next;
        S(1037) cpu->wzh=_gd();cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(1038) pins=_z80_fetch(cpu,pins);cpu->iff1=cpu->iff2;goto step_next;
        
        // ED 4E: IM 0 (M:1 T:4)
        // -- overlapped
        S(1039) cpu->im=0;goto fetch_next;
        
        // ED 4F: LD R,A (M:2 T:5)
        // -- generic
        S(1040) goto idle;
        // -- overlapped
        S(1041) cpu->r=cpu->a;goto fetch_next;
        
        // ED 50: IN D,(C) (M:2 T:8)
        // -- ioread
        S(1042) goto idle;
        S(1043) goto idle;
        S(1044) _wait();_ioread(cpu->bc);goto step_next;
        S(1045) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1046) cpu->d=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 51: OUT (C),D (M:2 T:8)
        // -- iowrite
        S(1047) goto idle;
        S(1048) _iowrite(cpu->bc,cpu->d);goto step_next;
        S(1049) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1050) goto idle;
        // -- overlapped
        S(1051) goto fetch_next;
        
        // ED 52: SBC HL,DE (M:2 T:11)
        // -- generic
        S(1052) _z80_sbc16(cpu,cpu->de);goto step_next;
        S(1053) goto idle;
        S(1054) goto idle;
        S(1055) goto idle;
        S(1056) goto idle;
        S(1057) goto idle;
        S(1058) goto idle;
        // -- overlapped
        S(1059) goto fetch_next;
        
        // ED 53: LD (nn),DE (M:5 T:16)
        // -- mread
        S(1060) goto idle;
        S(1061) _wait();_mread(cpu->pc++);goto step_next;
        S(1062) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1063) goto idle;
        S(1064) _wait();_mread(cpu->pc++);goto step_next;
        S(1065) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(1066) goto idle;
        S(1067) _wait();_mwrite(cpu->wz++,cpu->e);goto step_next;
        S(1068) goto idle;
        // -- mwrite
        S(1069) goto idle;
        S(1070) _wait();_mwrite(cpu->wz,cpu->d);goto step_next;
        S(1071) goto idle;
        // -- overlapped
        S(1072) goto fetch_next;
        
        // ED 56: IM 1 (M:1 T:4)
        // -- overlapped
        S(1073) cpu->im=1;goto fetch_next;
        
        // ED 57: LD A,I (M:2 T:5)
        // -- generic
        S(1074) goto idle;
        // -- overlapped
        S(1075) cpu->a=cpu->i;cpu->f=_z80_sziff2_flags(cpu, cpu->i);goto fetch_next;
        
        // ED 58: IN E,(C) (M:2 T:8)
        // -- ioread
        S(1076) goto idle;
        S(1077) goto idle;
        S(1078) _wait();_ioread(cpu->bc);goto step_next;
        S(1079) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1080) cpu->e=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 59: OUT (C),E (M:2 T:8)
        // -- iowrite
        S(1081) goto idle;
        S(1082) _iowrite(cpu->bc,cpu->e);goto step_next;
        S(1083) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1084) goto idle;
        // -- overlapped
        S(1085) goto fetch_next;
        
        // ED 5A: ADC HL,DE (M:2 T:11)
        // -- generic
        S(1086) _z80_adc16(cpu,cpu->de);goto step_next;
        S(1087) goto idle;
        S(1088) goto idle;
        S(1089) goto idle;
        S(1090) goto idle;
        S(1091) goto idle;
        S(1092) goto idle;
        // -- overlapped
        S(1093) goto fetch_next;
        
        // ED 5B: LD DE,(nn) (M:5 T:16)
        // -- mread
        S(1094) goto idle;
        S(1095) _wait();_mread(cpu->pc++);goto step_next;
        S(1096) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1097) goto idle;
        S(1098) _wait();_mread(cpu->pc++);goto step_next;
        S(1099) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(1100) goto idle;
        S(1101) _wait();_mread(cpu->wz++);goto step_next;
        S(1102) cpu->e=_gd();goto step_next;
        // -- mread
        S(1103) goto idle;
        S(1104) _wait();_mread(cpu->wz);goto step_next;
        S(1105) cpu->d=_gd();goto step_next;
        // -- overlapped
        S(1106) goto fetch_next;
        
        // ED 5E: IM 2 (M:1 T:4)
        // -- overlapped
        S(1107) cpu->im=2;goto fetch_next;
        
        // ED 5F: LD A,R (M:2 T:5)
        // -- generic
        S(1108) goto idle;
        // -- overlapped
        S(1109) cpu->a=cpu->r;cpu->f=_z80_sziff2_flags(cpu, cpu->r);goto fetch_next;
        
        // ED 60: IN H,(C) (M:2 T:8)
        // -- ioread
        S(1110) goto idle;
        S(1111) goto idle;
        S(1112) _wait();_ioread(cpu->bc);goto step_next;
        S(1113) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1114) cpu->hlx[cpu->hlx_idx].h=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 61: OUT (C),H (M:2 T:8)
        // -- iowrite
        S(1115) goto idle;
        S(1116) _iowrite(cpu->bc,cpu->hlx[cpu->hlx_idx].h);goto step_next;
        S(1117) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1118) goto idle;
        // -- overlapped
        S(1119) goto fetch_next;
        
        // ED 62: SBC HL,HL (M:2 T:11)
        // -- generic
        S(1120) _z80_sbc16(cpu,cpu->hl);goto step_next;
        S(1121) goto idle;
        S(1122) goto idle;
        S(1123) goto idle;
        S(1124) goto idle;
        S(1125) goto idle;
        S(1126) goto idle;
        // -- overlapped
        S(1127) goto fetch_next;
        
        // ED 63: LD (nn),HL (M:5 T:16)
        // -- mread
        S(1128) goto idle;
        S(1129) _wait();_mread(cpu->pc++);goto step_next;
        S(1130) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1131) goto idle;
        S(1132) _wait();_mread(cpu->pc++);goto step_next;
        S(1133) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(1134) goto idle;
        S(1135) _wait();_mwrite(cpu->wz++,cpu->l);goto step_next;
        S(1136) goto idle;
        // -- mwrite
        S(1137) goto idle;
        S(1138) _wait();_mwrite(cpu->wz,cpu->h);goto step_next;
        S(1139) goto idle;
        // -- overlapped
        S(1140) goto fetch_next;
        
        // ED 66: IM 0 (M:1 T:4)
        // -- overlapped
        S(1141) cpu->im=0;goto fetch_next;
        
        // ED 67: RRD (M:4 T:14)
        // -- mread
        S(1142) goto idle;
        S(1143) _wait();_mread(cpu->hl);goto step_next;
        S(1144) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1145) cpu->dlatch=_z80_rrd(cpu,cpu->dlatch);goto step_next;
        S(1146) goto idle;
        S(1147) goto idle;
        S(1148) goto idle;
        // -- mwrite
        S(1149) goto idle;
        S(1150) _wait();_mwrite(cpu->hl,cpu->dlatch);cpu->wz=cpu->hl+1;goto step_next;
        S(1151) goto idle;
        // -- overlapped
        S(1152) goto fetch_next;
        
        // ED 68: IN L,(C) (M:2 T:8)
        // -- ioread
        S(1153) goto idle;
        S(1154) goto idle;
        S(1155) _wait();_ioread(cpu->bc);goto step_next;
        S(1156) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1157) cpu->hlx[cpu->hlx_idx].l=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 69: OUT (C),L (M:2 T:8)
        // -- iowrite
        S(1158) goto idle;
        S(1159) _iowrite(cpu->bc,cpu->hlx[cpu->hlx_idx].l);goto step_next;
        S(1160) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1161) goto idle;
        // -- overlapped
        S(1162) goto fetch_next;
        
        // ED 6A: ADC HL,HL (M:2 T:11)
        // -- generic
        S(1163) _z80_adc16(cpu,cpu->hl);goto step_next;
        S(1164) goto idle;
        S(1165) goto idle;
        S(1166) goto idle;
        S(1167) goto idle;
        S(1168) goto idle;
        S(1169) goto idle;
        // -- overlapped
        S(1170) goto fetch_next;
        
        // ED 6B: LD HL,(nn) (M:5 T:16)
        // -- mread
        S(1171) goto idle;
        S(1172) _wait();_mread(cpu->pc++);goto step_next;
        S(1173) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1174) goto idle;
        S(1175) _wait();_mread(cpu->pc++);goto step_next;
        S(1176) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(1177) goto idle;
        S(1178) _wait();_mread(cpu->wz++);goto step_next;
        S(1179) cpu->l=_gd();goto step_next;
        // -- mread
        S(1180) goto idle;
        S(1181) _wait();_mread(cpu->wz);goto step_next;
        S(1182) cpu->h=_gd();goto step_next;
        // -- overlapped
        S(1183) goto fetch_next;
        
        // ED 6E: IM 0 (M:1 T:4)
        // -- overlapped
        S(1184) cpu->im=0;goto fetch_next;
        
        // ED 6F: RLD (M:4 T:14)
        // -- mread
        S(1185) goto idle;
        S(1186) _wait();_mread(cpu->hl);goto step_next;
        S(1187) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1188) cpu->dlatch=_z80_rld(cpu,cpu->dlatch);goto step_next;
        S(1189) goto idle;
        S(1190) goto idle;
        S(1191) goto idle;
        // -- mwrite
        S(1192) goto idle;
        S(1193) _wait();_mwrite(cpu->hl,cpu->dlatch);cpu->wz=cpu->hl+1;goto step_next;
        S(1194) goto idle;
        // -- overlapped
        S(1195) goto fetch_next;
        
        // ED 70: IN (C) (M:2 T:8)
        // -- ioread
        S(1196) goto idle;
        S(1197) goto idle;
        S(1198) _wait();_ioread(cpu->bc);goto step_next;
        S(1199) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1200) _z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 71: OUT (C),0 (M:2 T:8)
        // -- iowrite
        S(1201) goto idle;
        S(1202) _iowrite(cpu->bc,0);goto step_next;
        S(1203) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1204) goto idle;
        // -- overlapped
        S(1205) goto fetch_next;
        
        // ED 72: SBC HL,SP (M:2 T:11)
        // -- generic
        S(1206) _z80_sbc16(cpu,cpu->sp);goto step_next;
        S(1207) goto idle;
        S(1208) goto idle;
        S(1209) goto idle;
        S(1210) goto idle;
        S(1211) goto idle;
        S(1212) goto idle;
        // -- overlapped
        S(1213) goto fetch_next;
        
        // ED 73: LD (nn),SP (M:5 T:16)
        // -- mread
        S(1214) goto idle;
        S(1215) _wait();_mread(cpu->pc++);goto step_next;
        S(1216) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1217) goto idle;
        S(1218) _wait();_mread(cpu->pc++);goto step_next;
        S(1219) cpu->wzh=_gd();goto step_next;
        // -- mwrite
        S(1220) goto idle;
        S(1221) _wait();_mwrite(cpu->wz++,cpu->spl);goto step_next;
        S(1222) goto idle;
        // -- mwrite
        S(1223) goto idle;
        S(1224) _wait();_mwrite(cpu->wz,cpu->sph);goto step_next;
        S(1225) goto idle;
        // -- overlapped
        S(1226) goto fetch_next;
        
        // ED 76: IM 1 (M:1 T:4)
        // -- overlapped
        S(1227) cpu->im=1;goto fetch_next;
        
        // ED 78: IN A,(C) (M:2 T:8)
        // -- ioread
        S(1228) goto idle;
        S(1229) goto idle;
        S(1230) _wait();_ioread(cpu->bc);goto step_next;
        S(1231) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;goto step_next;
        // -- overlapped
        S(1232) cpu->a=_z80_in(cpu,cpu->dlatch);goto fetch_next;
        
        // ED 79: OUT (C),A (M:2 T:8)
        // -- iowrite
        S(1233) goto idle;
        S(1234) _iowrite(cpu->bc,cpu->a);goto step_next;
        S(1235) _wait();cpu->wz=cpu->bc+1;goto step_next;
        S(1236) goto idle;
        // -- overlapped
        S(1237) goto fetch_next;
        
        // ED 7A: ADC HL,SP (M:2 T:11)
        // -- generic
        S(1238) _z80_adc16(cpu,cpu->sp);goto step_next;
        S(1239) goto idle;
        S(1240) goto idle;
        S(1241) goto idle;
        S(1242) goto idle;
        S(1243) goto idle;
        S(1244) goto idle;
        // -- overlapped
        S(1245) goto fetch_next;
        
        // ED 7B: LD SP,(nn) (M:5 T:16)
        // -- mread
        S(1246) goto idle;
        S(1247) _wait();_mread(cpu->pc++);goto step_next;
        S(1248) cpu->wzl=_gd();goto step_next;
        // -- mread
        S(1249) goto idle;
        S(1250) _wait();_mread(cpu->pc++);goto step_next;
        S(1251) cpu->wzh=_gd();goto step_next;
        // -- mread
        S(1252) goto idle;
        S(1253) _wait();_mread(cpu->wz++);goto step_next;
        S(1254) cpu->spl=_gd();goto step_next;
        // -- mread
        S(1255) goto idle;
        S(1256) _wait();_mread(cpu->wz);goto step_next;
        S(1257) cpu->sph=_gd();goto step_next;
        // -- overlapped
        S(1258) goto fetch_next;
        
        // ED 7E: IM 2 (M:1 T:4)
        // -- overlapped
        S(1259) cpu->im=2;goto fetch_next;
        
        // ED A0: LDI (M:4 T:12)
        // -- mread
        S(1260) cpu->step = 1261; // Speedup
        S(1261) _wait();_mread(cpu->hl++);goto step_next_and_iterate;
        S(1262) cpu->dlatch=_gd();goto step_next_and_iterate;
        // -- mwrite
        S(1263) cpu->step = 1264; // Speedup
        S(1264) _wait();_mwrite(cpu->de++,cpu->dlatch);goto step_next_and_iterate;
        S(1265) cpu->step = 1266;
        // -- generic
        S(1266) _z80_ldi_ldd(cpu,cpu->dlatch); cpu->step = 1267; // Speedup.
        S(1267) cpu->step = 1268;
        // -- overlapped
        S(1268) goto fetch_next;
        
        // ED A1: CPI (M:3 T:12)
        // -- mread
        S(1269) goto idle;
        S(1270) _wait();_mread(cpu->hl++);goto step_next;
        S(1271) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1272) cpu->wz++;_z80_cpi_cpd(cpu,cpu->dlatch);goto step_next;
        S(1273) goto idle;
        S(1274) goto idle;
        S(1275) goto idle;
        S(1276) goto idle;
        // -- overlapped
        S(1277) goto fetch_next;
        
        // ED A2: INI (M:4 T:12)
        // -- generic
        S(1278) goto idle;
        // -- ioread
        S(1279) goto idle;
        S(1280) goto idle;
        S(1281) _wait();_ioread(cpu->bc);goto step_next;
        S(1282) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;cpu->b--;;goto step_next;
        // -- mwrite
        S(1283) goto idle;
        S(1284) _wait();_mwrite(cpu->hl++,cpu->dlatch);_z80_ini_ind(cpu,cpu->dlatch,cpu->c+1);goto step_next;
        S(1285) goto idle;
        // -- overlapped
        S(1286) goto fetch_next;
        
        // ED A3: OUTI (M:4 T:12)
        // -- generic
        S(1287) goto idle;
        // -- mread
        S(1288) goto idle;
        S(1289) _wait();_mread(cpu->hl++);goto step_next;
        S(1290) cpu->dlatch=_gd();cpu->b--;goto step_next;
        // -- iowrite
        S(1291) goto idle;
        S(1292) _iowrite(cpu->bc,cpu->dlatch);goto step_next;
        S(1293) _wait();cpu->wz=cpu->bc+1;_z80_outi_outd(cpu,cpu->dlatch);goto step_next;
        S(1294) goto idle;
        // -- overlapped
        S(1295) goto fetch_next;
        
        // ED A8: LDD (M:4 T:12)
        // -- mread
        S(1296) goto idle;
        S(1297) _wait();_mread(cpu->hl--);goto step_next;
        S(1298) cpu->dlatch=_gd();goto step_next;
        // -- mwrite
        S(1299) goto idle;
        S(1300) _wait();_mwrite(cpu->de--,cpu->dlatch);goto step_next;
        S(1301) goto idle;
        // -- generic
        S(1302) _z80_ldi_ldd(cpu,cpu->dlatch);goto step_next;
        S(1303) goto idle;
        // -- overlapped
        S(1304) goto fetch_next;
        
        // ED A9: CPD (M:3 T:12)
        // -- mread
        S(1305) goto idle;
        S(1306) _wait();_mread(cpu->hl--);goto step_next;
        S(1307) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1308) cpu->wz--;_z80_cpi_cpd(cpu,cpu->dlatch);goto step_next;
        S(1309) goto idle;
        S(1310) goto idle;
        S(1311) goto idle;
        S(1312) goto idle;
        // -- overlapped
        S(1313) goto fetch_next;
        
        // ED AA: IND (M:4 T:12)
        // -- generic
        S(1314) goto idle;
        // -- ioread
        S(1315) goto idle;
        S(1316) goto idle;
        S(1317) _wait();_ioread(cpu->bc);goto step_next;
        S(1318) cpu->dlatch=_gd();cpu->wz=cpu->bc-1;cpu->b--;;goto step_next;
        // -- mwrite
        S(1319) goto idle;
        S(1320) _wait();_mwrite(cpu->hl--,cpu->dlatch);_z80_ini_ind(cpu,cpu->dlatch,cpu->c-1);goto step_next;
        S(1321) goto idle;
        // -- overlapped
        S(1322) goto fetch_next;
        
        // ED AB: OUTD (M:4 T:12)
        // -- generic
        S(1323) goto idle;
        // -- mread
        S(1324) goto idle;
        S(1325) _wait();_mread(cpu->hl--);goto step_next;
        S(1326) cpu->dlatch=_gd();cpu->b--;goto step_next;
        // -- iowrite
        S(1327) goto idle;
        S(1328) _iowrite(cpu->bc,cpu->dlatch);goto step_next;
        S(1329) _wait();cpu->wz=cpu->bc-1;_z80_outi_outd(cpu,cpu->dlatch);goto step_next;
        S(1330) goto idle;
        // -- overlapped
        S(1331) goto fetch_next;
        
        // ED B0: LDIR (M:5 T:17)
        // -- mread
        S(1332) goto idle;
        S(1333) _wait();_mread(cpu->hl++);goto step_next;
        S(1334) cpu->dlatch=_gd();goto step_next;
        // -- mwrite
        S(1335) goto idle;
        S(1336) _wait();_mwrite(cpu->de++,cpu->dlatch);goto step_next;
        S(1337) goto idle;
        // -- generic
        S(1338) if(!_z80_ldi_ldd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1339) goto idle;
        // -- generic
        S(1340) cpu->wz=--cpu->pc;--cpu->pc;;goto step_next;
        S(1341) goto idle;
        S(1342) goto idle;
        S(1343) goto idle;
        S(1344) goto idle;
        // -- overlapped
        S(1345) goto fetch_next;
        
        // ED B1: CPIR (M:4 T:17)
        // -- mread
        S(1346) goto idle;
        S(1347) _wait();_mread(cpu->hl++);goto step_next;
        S(1348) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1349) cpu->wz++;if(!_z80_cpi_cpd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1350) goto idle;
        S(1351) goto idle;
        S(1352) goto idle;
        S(1353) goto idle;
        // -- generic
        S(1354) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1355) goto idle;
        S(1356) goto idle;
        S(1357) goto idle;
        S(1358) goto idle;
        // -- overlapped
        S(1359) goto fetch_next;
        
        // ED B2: INIR (M:5 T:17)
        // -- generic
        S(1360) goto idle;
        // -- ioread
        S(1361) goto idle;
        S(1362) goto idle;
        S(1363) _wait();_ioread(cpu->bc);goto step_next;
        S(1364) cpu->dlatch=_gd();cpu->wz=cpu->bc+1;cpu->b--;;goto step_next;
        // -- mwrite
        S(1365) goto idle;
        S(1366) _wait();_mwrite(cpu->hl++,cpu->dlatch);if (!_z80_ini_ind(cpu,cpu->dlatch,cpu->c+1)){_skip(5);};goto step_next;
        S(1367) goto idle;
        // -- generic
        S(1368) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1369) goto idle;
        S(1370) goto idle;
        S(1371) goto idle;
        S(1372) goto idle;
        // -- overlapped
        S(1373) goto fetch_next;
        
        // ED B3: OTIR (M:5 T:17)
        // -- generic
        S(1374) goto idle;
        // -- mread
        S(1375) goto idle;
        S(1376) _wait();_mread(cpu->hl++);goto step_next;
        S(1377) cpu->dlatch=_gd();cpu->b--;goto step_next;
        // -- iowrite
        S(1378) goto idle;
        S(1379) _iowrite(cpu->bc,cpu->dlatch);goto step_next;
        S(1380) _wait();cpu->wz=cpu->bc+1;if(!_z80_outi_outd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1381) goto idle;
        // -- generic
        S(1382) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1383) goto idle;
        S(1384) goto idle;
        S(1385) goto idle;
        S(1386) goto idle;
        // -- overlapped
        S(1387) goto fetch_next;
        
        // ED B8: LDDR (M:5 T:17)
        // -- mread
        S(1388) goto idle;
        S(1389) _wait();_mread(cpu->hl--);goto step_next;
        S(1390) cpu->dlatch=_gd();goto step_next;
        // -- mwrite
        S(1391) goto idle;
        S(1392) _wait();_mwrite(cpu->de--,cpu->dlatch);goto step_next;
        S(1393) goto idle;
        // -- generic
        S(1394) if(!_z80_ldi_ldd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1395) goto idle;
        // -- generic
        S(1396) cpu->wz=--cpu->pc;--cpu->pc;;goto step_next;
        S(1397) goto idle;
        S(1398) goto idle;
        S(1399) goto idle;
        S(1400) goto idle;
        // -- overlapped
        S(1401) goto fetch_next;
        
        // ED B9: CPDR (M:4 T:17)
        // -- mread
        S(1402) goto idle;
        S(1403) _wait();_mread(cpu->hl--);goto step_next;
        S(1404) cpu->dlatch=_gd();goto step_next;
        // -- generic
        S(1405) cpu->wz--;if(!_z80_cpi_cpd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1406) goto idle;
        S(1407) goto idle;
        S(1408) goto idle;
        S(1409) goto idle;
        // -- generic
        S(1410) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1411) goto idle;
        S(1412) goto idle;
        S(1413) goto idle;
        S(1414) goto idle;
        // -- overlapped
        S(1415) goto fetch_next;
        
        // ED BA: INDR (M:5 T:17)
        // -- generic
        S(1416) goto idle;
        // -- ioread
        S(1417) goto idle;
        S(1418) goto idle;
        S(1419) _wait();_ioread(cpu->bc);goto step_next;
        S(1420) cpu->dlatch=_gd();cpu->wz=cpu->bc-1;cpu->b--;;goto step_next;
        // -- mwrite
        S(1421) goto idle;
        S(1422) _wait();_mwrite(cpu->hl--,cpu->dlatch);if (!_z80_ini_ind(cpu,cpu->dlatch,cpu->c-1)){_skip(5);};goto step_next;
        S(1423) goto idle;
        // -- generic
        S(1424) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1425) goto idle;
        S(1426) goto idle;
        S(1427) goto idle;
        S(1428) goto idle;
        // -- overlapped
        S(1429) goto fetch_next;
        
        // ED BB: OTDR (M:5 T:17)
        // -- generic
        S(1430) goto idle;
        // -- mread
        S(1431) goto idle;
        S(1432) _wait();_mread(cpu->hl--);goto step_next;
        S(1433) cpu->dlatch=_gd();cpu->b--;goto step_next;
        // -- iowrite
        S(1434) goto idle;
        S(1435) _iowrite(cpu->bc,cpu->dlatch);goto step_next;
        S(1436) _wait();cpu->wz=cpu->bc-1;if(!_z80_outi_outd(cpu,cpu->dlatch)){_skip(5);};goto step_next;
        S(1437) goto idle;
        // -- generic
        S(1438) cpu->wz=--cpu->pc;--cpu->pc;goto step_next;
        S(1439) goto idle;
        S(1440) goto idle;
        S(1441) goto idle;
        S(1442) goto idle;
        // -- overlapped
        S(1443) goto fetch_next;
        
        // CB 00: cb (M:1 T:4)
        // -- overlapped
        S(1444) {uint8_t z=cpu->opcode&7;_z80_cb_action(cpu,z,z);};goto fetch_next;
        
        // CB 00: cbhl (M:3 T:11)
        // -- mread
        S(1445) cpu->step = 1445; // Speedup
        S(1446) _wait();_mread(cpu->hl);goto step_next_and_iterate;
        S(1447) cpu->dlatch=_gd();if(!_z80_cb_action(cpu,6,6)){_skip(3);};goto step_next_and_iterate;
        S(1448) cpu->step = 1449;
        // -- mwrite
        S(1449) cpu->step = 1450;
        S(1450) _wait();_mwrite(cpu->hl,cpu->dlatch);goto step_next_and_iterate;
        S(1451) cpu->step = 1452;
        // -- overlapped
        S(1452) goto fetch_next;
        
        // CB 00: ddfdcb (M:6 T:18)
        // -- generic
        S(1453) _wait();_mread(cpu->pc++);goto step_next;
        // -- generic
        S(1454) _z80_ddfdcb_addr(cpu,pins);goto step_next;
        // -- mread
        S(1455) goto idle;
        S(1456) _wait();_mread(cpu->pc++);goto step_next;
        S(1457) cpu->opcode=_gd();goto step_next;
        S(1458) goto idle;
        S(1459) goto idle;
        // -- mread
        S(1460) goto idle;
        S(1461) _wait();_mread(cpu->addr);goto step_next;
        S(1462) cpu->dlatch=_gd();if(!_z80_cb_action(cpu,6,cpu->opcode&7)){_skip(3);};goto step_next;
        S(1463) goto idle;
        // -- mwrite
        S(1464) goto idle;
        S(1465) _wait();_mwrite(cpu->addr,cpu->dlatch);goto step_next;
        S(1466) goto idle;
        // -- overlapped
        S(1467) goto fetch_next;
        
        //  00: int_im0 (M:6 T:9)
        // -- generic
        S(1468) cpu->iff1=cpu->iff2=false;goto step_next;
        // -- generic
        S(1469) pins|=(Z80_M1|Z80_IORQ);goto step_next;
        // -- generic
        S(1470) _wait();cpu->opcode=_z80_get_db(pins);goto step_next;
        // -- generic
        S(1471) pins=_z80_refresh(cpu,pins);goto step_next;
        // -- generic
        S(1472) cpu->step=_z80_optable[cpu->opcode];goto step_next;
        // -- overlapped
        S(1473) goto fetch_next;
        
        //  00: int_im1 (M:7 T:16)
        // -- generic
        S(1474) cpu->iff1=cpu->iff2=false;goto step_next;
        // -- generic
        S(1475) pins|=(Z80_M1|Z80_IORQ);goto step_next;
        // -- generic
        S(1476) _wait();goto step_next;
        // -- generic
        S(1477) pins=_z80_refresh(cpu,pins);goto step_next;
        S(1478) goto idle;
        S(1479) goto idle;
        // -- mwrite
        S(1480) goto idle;
        S(1481) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(1482) goto idle;
        // -- mwrite
        S(1483) goto idle;
        S(1484) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=cpu->pc=0x0038;goto step_next;
        S(1485) goto idle;
        // -- overlapped
        S(1486) goto fetch_next;
        
        //  00: int_im2 (M:9 T:22)
        // -- generic
        S(1487) cpu->iff1=cpu->iff2=false;goto step_next;
        // -- generic
        S(1488) pins|=(Z80_M1|Z80_IORQ);goto step_next;
        // -- generic
        S(1489) _wait();cpu->dlatch=_z80_get_db(pins);goto step_next;
        // -- generic
        S(1490) pins=_z80_refresh(cpu,pins);goto step_next;
        S(1491) goto idle;
        S(1492) goto idle;
        // -- mwrite
        S(1493) goto idle;
        S(1494) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(1495) goto idle;
        // -- mwrite
        S(1496) goto idle;
        S(1497) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wzl=cpu->dlatch;cpu->wzh=cpu->i;goto step_next;
        S(1498) goto idle;
        // -- mread
        S(1499) goto idle;
        S(1500) _wait();_mread(cpu->wz++);goto step_next;
        S(1501) cpu->dlatch=_gd();goto step_next;
        // -- mread
        S(1502) goto idle;
        S(1503) _wait();_mread(cpu->wz);goto step_next;
        S(1504) cpu->wzh=_gd();cpu->wzl=cpu->dlatch;cpu->pc=cpu->wz;goto step_next;
        // -- overlapped
        S(1505) goto fetch_next;
        
        //  00: nmi (M:5 T:14)
        // -- generic
        S(1506) _wait();cpu->iff1=false;goto step_next;
        // -- generic
        S(1507) pins=_z80_refresh(cpu,pins);goto step_next;
        S(1508) goto idle;
        S(1509) goto idle;
        // -- mwrite
        S(1510) goto idle;
        S(1511) _wait();_mwrite(--cpu->sp,cpu->pch);goto step_next;
        S(1512) goto idle;
        // -- mwrite
        S(1513) goto idle;
        S(1514) _wait();_mwrite(--cpu->sp,cpu->pcl);cpu->wz=cpu->pc=0x0066;goto step_next;
        S(1515) goto idle;
        // -- overlapped
        S(1516) goto fetch_next;

    }
idle: {
        /* a run of steps that only pass the time: take as many as are
           left in one go */
        uint32_t k = _z80_idle[cpu->step];
        if (k > n) k = n;
        cpu->step += k;
        cpu->int_bits = pins & Z80_INT;
        n -= k;
        if (n) goto next_tick;
        *left = 0;
        return pins;
    }
fetch_next: pins = _z80_fetch(cpu, pins);
step_next:  cpu->step += 1;
    cpu->int_bits = pins & Z80_INT;
    n--;
    if (pins & Z80_MREQ) {
        const uint16_t addr = Z80_GET_ADDR(pins);
        if (pins & Z80_RD) {
            Z80_SET_DATA(pins, mem_rd(mem, addr));
        }
        else if (pins & Z80_WR) {
            mem_wr(mem, addr, Z80_GET_DATA(pins));
        }
    }
    else if (pins & Z80_IORQ) {
        *left = n;
        return pins;
    }
    if (n) goto next_tick;
    *left = 0;
    return pins;
/* as step_next, but a step with no bus cycle or INT runs into the next
   one within the same tick */
step_next_and_iterate:
    if (pins & (Z80_INT|Z80_MREQ|Z80_IORQ)) goto step_next;
    cpu->step += 1;
    cpu->int_bits = 0;
    goto next_tick;
#undef S
}
#pragma GCC pop_options  /* MODIFIED (md-speccy): end of -O2 region */

#undef _sa
#undef _sax
#undef _sad
#undef _sadx
#undef _gd
#undef _skip
#undef _fetch_dd
#undef _fetch_fd
#undef _fetch_ed
#undef _fetch_cb
#undef _mread
#undef _mwrite
#undef _ioread
#undef _iowrite
#undef _wait
#undef _cc_nz
#undef _cc_z
#undef _cc_nc
#undef _cc_c
#undef _cc_po
#undef _cc_pe
#undef _cc_p
#undef _cc_m

#endif // CHIPS_IMPL
