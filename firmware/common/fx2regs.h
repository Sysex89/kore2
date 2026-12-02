/*
 * FX2LP (CY7C68013A) registers used by fw-B (firmware/), copied from fw-A's
 * fw/common/fx2regs.h at adf55b4 (2026-11-07) and extended with EP2 and EP6.
 * The addresses come from the Cypress EZ-USB TRM register summary; the EP2/EP6
 * ones were checked against fx2lib's include/fx2regs.h. Add as needed.
 *
 * Two builds:
 *   SDCC (the device)  registers are XDATA addresses in the USB core.
 *   FX2_HOST_TEST      the same names index fx2_xdata[], a plain array the
 *                      host tests own, so the EP0 code runs under gcc.
 */
#ifndef FX2REGS_H
#define FX2REGS_H

#include <stdint.h>

#ifdef FX2_HOST_TEST
extern uint8_t fx2_xdata[0x10000];
#define FX2_XREG(a) (fx2_xdata[(a)])
#define FX2_XBUF(a) (&fx2_xdata[(a)])
#define __code
#define __xdata
#define __data
#define __idata
#define __reentrant
void host_ep0_arm(uint8_t n); /* the tests capture each EP0 IN packet here */
#define EP0_ARM(n) host_ep0_arm(n)
void host_ep6_commit(uint8_t n); /* each EP6 IN packet the firmware hands to the core */
void host_ep2_rearm(void);       /* each EP2 OUT buffer the firmware gives back */
#define EP6_COMMIT(n) host_ep6_commit(n)
#define EP2_REARM() host_ep2_rearm()
#else
#define FX2_XREG(a) (*(volatile __xdata uint8_t *)(a))
#define FX2_XBUF(a) ((volatile __xdata uint8_t *)(a))
#endif

/* IRQ flag registers clear the bits written as 1; the mock array cannot, so
 * the host build clears them by hand. */
#ifdef FX2_HOST_TEST
#define FX2_CLEAR_IRQ(reg, bits) ((reg) &= (uint8_t)~(bits))
#else
#define FX2_CLEAR_IRQ(reg, bits) ((reg) = (bits))
#endif

/* Three cycles after writing a register that crosses into the USB core's clock
 * domain, before touching it again. Stock puts three nops after its EP0 and
 * EP1 byte-count writes; fw-A copies that for EP1 from M2 on and for EP0 from
 * 2026-11-07 on (every image). */
#ifdef FX2_HOST_TEST
#define SYNCDELAY
#else
#define SYNCDELAY __asm__("nop\n\tnop\n\tnop")
#endif

/* The same for the FIFO registers (FIFORESET, EPxCFG, EPxBCH/L): four nops, as
 * fx2lib's default, which covers every CPU and IFCLK speed pair. */
#ifdef FX2_HOST_TEST
#define SYNCDELAY4
#else
#define SYNCDELAY4 __asm__("nop\n\tnop\n\tnop\n\tnop")
#endif

/* ---- general ---- */
#define CPUCS FX2_XREG(0xE600)      /* b4:3 CLKSPD (00 12, 01 24, 10 48 MHz), b1 CLKOE */
#define CPUCS_24MHZ_CLKOUT 0x0A     /* what stock v8 and v10 run with (FIRMWARE_NOTES 10.8) */

/* ---- endpoint configuration ---- */
#define EP1OUTCFG FX2_XREG(0xE610)
#define EP1INCFG FX2_XREG(0xE611)
#define EP1CFG_VALID_BULK 0xA0 /* b7 VALID, b5:4 type 10 = bulk; stock writes this to both */
#define EP2CFG FX2_XREG(0xE612)
#define EP4CFG FX2_XREG(0xE613)
#define EP6CFG FX2_XREG(0xE614)
#define EP8CFG FX2_XREG(0xE615)
#define EPCFG_VALID 0x80
#define EP2CFG_OUT_BULK_512_DOUBLE 0xA2 /* b7 VALID, b6 0 = OUT, b5:4 10 bulk, b3 0 = 512, b1:0 10 double */
#define EP6CFG_IN_BULK_512_DOUBLE 0xE2  /* the same with b6 1 = IN */
#define REVCTL FX2_XREG(0xE60B)         /* 0: the classic arming (EPxBCL with SKIP gives an OUT buffer back) */
#define EP2FIFOCFG FX2_XREG(0xE618)
#define EP6FIFOCFG FX2_XREG(0xE61A)     /* 0: AUTOOUT/AUTOIN off, the 8051 moves every packet itself */
#define FIFORESET FX2_XREG(0xE604)
#define FIFORESET_NAKALL 0x80           /* the host is NAKed on every FIFO endpoint during the reset */

/* ---- interrupt request flags (polled here; write 1 to clear) ---- */
#define USBIE FX2_XREG(0xE65C)
#define USBIRQ FX2_XREG(0xE65D)
#define EPIE FX2_XREG(0xE65E)
#define EPIRQ FX2_XREG(0xE65F)
#define USBIRQ_SUDAV 0x01   /* SETUP packet in SETUPDAT */
#define USBIRQ_SOF 0x02
#define USBIRQ_SUTOK 0x04
#define USBIRQ_SUSP 0x08
#define USBIRQ_URES 0x10    /* USB bus reset */
#define USBIRQ_HSGRANT 0x20 /* the host granted high speed */
#define USBIRQ_EP0ACK 0x40

/* ---- USB control ---- */
#define USBCS FX2_XREG(0xE680)
#define USBCS_HSM 0x80      /* read: running at high speed */
#define USBCS_DISCON 0x08   /* 1 = drop the pull-up (looks unplugged) */
#define USBCS_RENUM 0x02    /* 1 = the 8051 answers EP0, not the core's default device */

#define TOGCTL FX2_XREG(0xE683)
#define TOGCTL_R 0x20       /* reset the data toggle of the selected endpoint */
#define TOGCTL_IO 0x10      /* 1 = IN endpoint */

/* ---- endpoint 0 and 1 ---- */
#define EP0BCH FX2_XREG(0xE68A)
#define EP0BCL FX2_XREG(0xE68B) /* writing it arms EP0 IN with that many bytes */
#define EP1OUTBC FX2_XREG(0xE68D)
#define EP1INBC FX2_XREG(0xE68F)
#define EP0CS FX2_XREG(0xE6A0)
#define EP1OUTCS FX2_XREG(0xE6A1)
#define EP1INCS FX2_XREG(0xE6A2)
#define EPCS_HSNAK 0x80     /* EP0CS: status stage NAKed until firmware writes 1 */
#define EPCS_BUSY 0x02      /* the core owns the buffer: IN not yet taken by the host, OUT armed and empty */
#define EPCS_STALL 0x01

/* ---- endpoints 2 and 6 (fw-B's MIDI stream), driven by the 8051 (AUTOOUT
 * and AUTOIN off, the reset value): it reads an OUT packet from EP2FIFOBUF and
 * gives the buffer back by writing EP2BCL with SKIP (b7) set; it writes an IN
 * packet into EP6FIFOBUF and hands it to the core by writing EP6BCH, then
 * EP6BCL with the count. Each is double-buffered: the FIFOBUF address always
 * shows the buffer the 8051 owns. ---- */
#define EP2BCH FX2_XREG(0xE690)
#define EP2BCL FX2_XREG(0xE691)
#define EP6BCH FX2_XREG(0xE698)
#define EP6BCL FX2_XREG(0xE699)
#define EP2CS FX2_XREG(0xE6A3)
#define EP6CS FX2_XREG(0xE6A5)
#define EPCS_FULL 0x08      /* EP2..8: every buffer is full (IN: the 8051 must wait) */
#define EPCS_EMPTY 0x04     /* EP2..8: no buffer holds data (OUT: nothing from the host) */
#define EP2BCL_SKIP 0x80
#define EP2FIFOBUF FX2_XBUF(0xF000) /* 512 bytes */
#define EP6FIFOBUF FX2_XBUF(0xF800) /* 512 bytes */
#ifndef FX2_HOST_TEST
#define EP6_COMMIT(n) do { EP6BCH = 0; SYNCDELAY4; EP6BCL = (n); SYNCDELAY4; } while (0)
#define EP2_REARM() do { EP2BCL = EP2BCL_SKIP; SYNCDELAY4; } while (0)
#endif

#define SETUPDAT FX2_XBUF(0xE6B8) /* the 8-byte SETUP packet */
#define EP0BUF FX2_XBUF(0xE740)   /* 64 bytes */
#define EP0_SIZE 64
#define EP1OUTBUF FX2_XBUF(0xE780) /* 64 bytes */
#define EP1INBUF FX2_XBUF(0xE7C0)  /* 64 bytes */
#define EP1_SIZE 64

/* ---- I2C controller (M3 on). Only the I2C code touches it, through these
 * accessors: the host build replaces them with a model of the controller,
 * since a plain array cannot answer a byte read. ---- */
#define I2CS FX2_XREG(0xE678)
#define I2DAT FX2_XREG(0xE679)
#define I2CTL FX2_XREG(0xE67A)  /* b0 400 kHz; stock never writes it */
#define I2CS_START 0x80
#define I2CS_STOP 0x40          /* reads 1 until the STOP condition is on the bus */
#define I2CS_LASTRD 0x20        /* the next byte read is the last: the master NACKs it */
#define I2CS_BERR 0x04          /* bus error */
#define I2CS_ACK 0x02           /* the slave acknowledged the last byte written */
#define I2CS_DONE 0x01          /* the last byte transfer finished */
#ifdef FX2_HOST_TEST
uint8_t host_i2cs_get(void);
void host_i2cs_set(uint8_t v);
uint8_t host_i2dat_get(void);
void host_i2dat_set(uint8_t v);
#define I2CS_GET() host_i2cs_get()
#define I2CS_SET(v) host_i2cs_set(v)
#define I2DAT_GET() host_i2dat_get()
#define I2DAT_SET(v) host_i2dat_set(v)
#else
#define I2CS_GET() (I2CS)
#define I2CS_SET(v) (I2CS = (v))
#define I2DAT_GET() (I2DAT)
#define I2DAT_SET(v) (I2DAT = (v))
#endif

/* ---- ports and interrupt pins (M3 on) ---- */
#define PORTACFG FX2_XREG(0xE670)  /* b0 PA0 is INT0#, b1 PA1 is INT1# */
#define INTSETUP FX2_XREG(0xE668)  /* autovectoring of INT2/INT4; stock writes 0 */

/* SFRs. The host build keeps them in fx2_sfr[], indexed by SFR address. */
#ifdef FX2_HOST_TEST
extern uint8_t fx2_sfr[256];
#define IOA (fx2_sfr[0x80])
#define TCON (fx2_sfr[0x88])
#define TMOD (fx2_sfr[0x89])
#define TL0 (fx2_sfr[0x8A])
#define TH0 (fx2_sfr[0x8C])
#define IOC (fx2_sfr[0xA0])
#define IE (fx2_sfr[0xA8])
#define IOE (fx2_sfr[0xB1])
#define OEA (fx2_sfr[0xB2])
#define OEB (fx2_sfr[0xB3])
#define OEC (fx2_sfr[0xB4])
#define OED (fx2_sfr[0xB5])
#define OEE (fx2_sfr[0xB6])
#define IOD (fx2_sfr[0xB0])
#define CKCON (fx2_sfr[0x8E])
#define SCON0 (fx2_sfr[0x98])
#define SBUF0 (fx2_sfr[0x99])
#define IP (fx2_sfr[0xB8])
#define T2CON (fx2_sfr[0xC8])
#define RCAP2L (fx2_sfr[0xCA])
#define RCAP2H (fx2_sfr[0xCB])
#define TL2 (fx2_sfr[0xCC])
#define TH2 (fx2_sfr[0xCD])
#define TCON_SET(bit) (TCON |= TCON_##bit)
#define TCON_CLR(bit) (TCON &= (uint8_t)~TCON_##bit)
#define SCON0_GET(bit) (SCON0 & SCON0_##bit)
#define SCON0_CLR(bit) (SCON0 &= (uint8_t)~SCON0_##bit)
#define SCON0_SET(bit) (SCON0 |= SCON0_##bit)
#define ES0_SET() (IE |= IE_ES0)
#define PS0_SET() (IP |= IP_PS0)
#define EA_SET() (IE |= IE_EA)
#define __interrupt(n)
#else
/* The FX2 has no Port 2: SFR 0xA0 is IOC, and MOVX @R0/@R1 take their upper
 * address byte from MPAGE (SFR 0x92). SDCC's startup assumes a plain 8051 and
 * initialises XDATA (XINIT) and pdata (PSEG) through P2 and MOVX @Ri, which
 * here would write IOC and page 0 of the code. So no image has initialised
 * __xdata or __pdata variables; firmware/Makefile rejects a link that has
 * (FIRMWARE_NOTES 10.19). */
__sfr __at(0x80) IOA;
__sfr __at(0x88) TCON;
__sfr __at(0x89) TMOD;
__sfr __at(0x8A) TL0;
__sfr __at(0x8C) TH0;
__sfr __at(0xA0) IOC;
__sfr __at(0xA8) IE;
__sfr __at(0xB1) IOE;
__sfr __at(0xB2) OEA;
__sfr __at(0xB3) OEB;
__sfr __at(0xB4) OEC;
__sfr __at(0xB5) OED;
__sfr __at(0xB6) OEE;
__sfr __at(0xB0) IOD;
__sfr __at(0x8E) CKCON;
__sfr __at(0x98) SCON0;
__sfr __at(0x99) SBUF0;
__sfr __at(0xB8) IP;
__sfr __at(0xC8) T2CON;
__sfr __at(0xCA) RCAP2L;
__sfr __at(0xCB) RCAP2H;
__sfr __at(0xCC) TL2;
__sfr __at(0xCD) TH2;
/* TCON's bits, written one at a time (setb/clr). A byte-wide read-modify-write
 * (orl/anl TCON) could overwrite a flag the hardware sets in the same
 * instruction: IE0/IE1 on an edge, TF0 on an overflow. */
__sbit __at(0x88) IT0;
__sbit __at(0x89) IE0;
__sbit __at(0x8A) IT1;
__sbit __at(0x8B) IE1;
__sbit __at(0x8C) TR0;
__sbit __at(0x8D) TF0;
#define TCON_SET(bit) ((bit) = 1)
#define TCON_CLR(bit) ((bit) = 0)
/* UART0's flags and its interrupt's enable and priority, also as bits (the
 * hardware sets RI and TI). */
__sbit __at(0x98) RI;
__sbit __at(0x99) TI;
__sbit __at(0x9A) RB8;
__sbit __at(0xAC) ES0;
__sbit __at(0xAF) EA;
__sbit __at(0xBC) PS0;
#define SCON0_GET(bit) (bit)
#define SCON0_CLR(bit) ((bit) = 0)
#define SCON0_SET(bit) ((bit) = 1)
#define ES0_SET() (ES0 = 1)
#define PS0_SET() (PS0 = 1)
#define EA_SET() (EA = 1)
#endif
#define TCON_IT0 0x01  /* INT0 on the falling edge */
#define TCON_IE0 0x02  /* INT0 seen (hardware clears it when the ISR is entered) */
#define TCON_IT1 0x04
#define TCON_IE1 0x08
#define TCON_TR0 0x10  /* timer 0 runs */
#define TCON_TF0 0x20  /* timer 0 overflowed (cleared by its ISR, or by hand when polled) */
#define TMOD_T0_16BIT 0x01 /* timer 0 mode 1: 16 bits, counting CLKOUT / 12 (CKCON.3 = 0, its reset value) */
#define IE_EX0 0x01
#define IE_EX1 0x04
#define IE_ES0 0x10 /* UART0 */
#define IE_EA 0x80
#define IP_PS0 0x10 /* UART0 at high priority */
#define SCON0_RI 0x01 /* a byte received (set by the hardware) */
#define SCON0_TI 0x02 /* a byte sent (set by the hardware; setting it by hand raises the interrupt too) */
#define SCON0_RB8 0x04 /* mode 1: the stop bit of the last byte received (0 = framing error) */
#define SCON0_MODE1_REN 0x50 /* mode 1 (8 data bits, one start and one stop bit), receiver on */
#define T2CON_BAUD 0x34 /* RCLK and TCLK: timer 2 makes both baud rates; TR2: it runs */
#define CKCON_T1M_T2M 0x30 /* timers 1 and 2 at CLKOUT / 4; T0M stays 0 (timer 0 at CLKOUT / 12) */

#endif
