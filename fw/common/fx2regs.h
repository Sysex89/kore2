/*
 * FX2LP (CY7C68013A) registers used by fw-A, written from the Cypress EZ-USB
 * TRM register summary. Only what the images use; add as needed.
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
void host_ep0_arm(uint8_t n); /* the tests capture each EP0 IN packet here */
#define EP0_ARM(n) host_ep0_arm(n)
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
 * EP1 byte-count writes; fw-A copies that from M2 on. */
#ifdef FX2_HOST_TEST
#define SYNCDELAY
#else
#define SYNCDELAY __asm__("nop\n\tnop\n\tnop")
#endif

/* ---- general ---- */
#define CPUCS FX2_XREG(0xE600)      /* b4:3 CLKSPD (00 12, 01 24, 10 48 MHz), b1 CLKOE */
#define CPUCS_24MHZ_CLKOUT 0x0A     /* what stock v8 and v10 run with (FIRMWARE_NOTES 10.8) */

/* ---- endpoint configuration ---- */
#define EP1OUTCFG FX2_XREG(0xE610)
#define EP1INCFG FX2_XREG(0xE611)
#define EP1CFG_VALID_BULK 0xA0 /* b7 VALID, b5:4 type 10 = bulk; stock writes this to both */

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

#define SETUPDAT FX2_XBUF(0xE6B8) /* the 8-byte SETUP packet */
#define EP0BUF FX2_XBUF(0xE740)   /* 64 bytes */
#define EP0_SIZE 64
#define EP1OUTBUF FX2_XBUF(0xE780) /* 64 bytes */
#define EP1INBUF FX2_XBUF(0xE7C0)  /* 64 bytes */
#define EP1_SIZE 64

#endif
