/*
 * The 5-pin MIDI jacks (din.h). The UART setup and the receive half of the
 * ISR are fw-A's (fw/common/midi.c at adf55b4); the send ring, the parser and
 * the link to the USB-MIDI stream are B1's.
 *
 * Both rings are single-producer single-consumer, with byte-wide indices:
 *   receive  the ISR alone writes rx_w, the main loop alone rx_r;
 *   send     the main loop alone writes tx_w, the ISR alone tx_r.
 * tx_busy is set by the main loop only when it is 0, and cleared by the ISR
 * only when it finds the send ring empty. A byte is started by setting TI by
 * hand, which raises the interrupt as if a byte had just left: the ISR alone
 * writes SBUF0, so the two sides never race for it. The ordering that makes
 * it safe: din_send() stores the bytes, then moves tx_w, then looks at
 * tx_busy. If the ISR emptied the ring before tx_w moved, tx_busy is 0 by
 * then and the kick starts the new bytes; if after, the ISR sends them.
 */
#include "din.h"
#include "debug.h"
#include "desc.h"
#include "fx2regs.h"
#include "umidi.h"
#include "usb.h"

#if defined(FWB_SCRATCH) && !defined(FX2_HOST_TEST)
/* B4: the rings in the FX2LP's 512 bytes of data RAM at 0xE000..0xE1FF,
 * which is not part of the 16 KB code RAM, so that the code has room (the
 * FX2LP's memory map; on the unit not yet used before B4). */
static __xdata __at(0xE000) uint8_t rx_ring[DIN_RX_RING];
static __xdata __at(0xE100) uint8_t tx_ring[DIN_TX_RING];
#else
static __xdata uint8_t rx_ring[DIN_RX_RING];
static __xdata uint8_t tx_ring[DIN_TX_RING];
#endif
static volatile __data uint8_t rx_w, rx_r, tx_w, tx_r, tx_busy;
static __xdata uint8_t rx_last[8], tx_last[8];

volatile __xdata uint16_t din_rx_bytes, din_tx_bytes;
volatile __xdata uint8_t din_rx_dropped, din_framing;
__xdata uint16_t din_rx_events, din_tx_events, din_tx_waits;
__xdata uint8_t din_rx_stray, din_rx_cut, din_rx_peak;

__xdata uint8_t din_ev[2][4];
static __xdata uint8_t ev_n, ev_i; /* events din_parse made from the last byte, and how many went to the host */

/* The parser's state. msg[0] is the status byte of the open message (kept as
 * running status after a channel message ends), or SysEx bytes not yet sent
 * (up to 2). */
static __xdata uint8_t msg[3];
static __xdata uint8_t msg_n;  /* bytes in msg[] */
static __xdata uint8_t need;   /* data bytes the open message takes; 0 = none open */
static __xdata uint8_t sysex;  /* inside a SysEx */

#ifdef FX2_HOST_TEST
void host_uart_tx(uint8_t b); /* the tests see every byte sent and play TI */
void host_uart_kick(void);    /* TI set by hand: the tests call the ISR, as the 8051 would at once */
#define UART_TX(b) host_uart_tx(b)
#define UART_KICK() (SCON0_SET(TI), host_uart_kick())
#else
#define UART_TX(b) (SBUF0 = (b))
#define UART_KICK() SCON0_SET(TI)
#endif

/* Bytes in an event, by Code Index Number (USB MIDI 1.0, table 4-1). CIN 0
 * and 1 never get here (umidi_peek drops them). */
static const __code uint8_t cin_len[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1};

static void parse_reset(void)
{
    msg_n = 0;
    need = 0;
    sysex = 0;
    ev_n = 0;
    ev_i = 0;
}

void din_init(void)
{
    rx_w = 0;
    rx_r = 0;
    tx_w = 0;
    tx_r = 0;
    tx_busy = 0;
    din_rx_bytes = 0;
    din_tx_bytes = 0;
    din_rx_dropped = 0;
    din_framing = 0;
    din_rx_events = 0;
    din_tx_events = 0;
    din_tx_waits = 0;
    din_rx_stray = 0;
    din_rx_cut = 0;
    din_rx_peak = 0;
    parse_reset();
    /* fw-A's uart_init, from stock's (fw/common/midi.c): timer 2 as the baud
     * generator, CLKOUT / (32 * (65536 - RCAP2)) = 24 MHz / (32 * 24) =
     * 31,250 baud. Only CKCON's timer-clock bits are set; its low bits are the
     * MOVX stretch. */
    TL2 = 0;
    TH2 = 0;
    RCAP2H = 0xFF;
    RCAP2L = 0xE8;
    CKCON |= CKCON_T1M_T2M;
    T2CON = T2CON_BAUD;
    SCON0 = SCON0_MODE1_REN; /* TI and RI clear */
    PS0_SET();
    ES0_SET();
    EA_SET(); /* the UART's is the only interrupt fw-B enables */
}

void din_isr(void) __interrupt(4)
{
    uint8_t i, b;
    if (SCON0_GET(TI)) {
        SCON0_CLR(TI);
        i = tx_r;
        if (i != tx_w) {
            b = tx_ring[i];
            UART_TX(b);
            tx_r = (uint8_t)((i + 1) & (DIN_TX_RING - 1));
            tx_last[(uint8_t)din_tx_bytes & 7] = b;
            din_tx_bytes++;
        } else
            tx_busy = 0;
    }
    if (SCON0_GET(RI)) {
        b = SBUF0;
        i = rx_w;
        if ((uint8_t)(i + 1) != rx_r) {
            rx_ring[i] = b;
            rx_w = (uint8_t)(i + 1);
            rx_last[(uint8_t)din_rx_bytes & 7] = b;
            din_rx_bytes++;
        } else if (din_rx_dropped != 0xFF)
            din_rx_dropped++;
        if (!SCON0_GET(RB8) && din_framing != 0xFF)
            din_framing++;
        SCON0_CLR(RI);
    }
}

static void ev(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    __xdata uint8_t *e = din_ev[ev_n++];
    e[0] = (uint8_t)(CABLE_DIN << 4 | cin);
    e[1] = b1;
    e[2] = b2;
    e[3] = b3;
}

/* The SysEx bytes in msg[] as the event that ends the SysEx (CIN 5..7 for
 * 1..3 bytes). */
static void sysex_end(void)
{
    ev((uint8_t)(CIN_SYSEX_START + msg_n), msg[0], msg_n > 1 ? msg[1] : 0, msg_n > 2 ? msg[2] : 0);
}

uint8_t din_parse(uint8_t b)
{
    ev_n = 0;
    ev_i = 0;
    if (b >= 0xF8) { /* real time: anywhere, and changes nothing */
        ev(CIN_SINGLE_BYTE, b, 0, 0);
        return ev_n;
    }
    if (b & 0x80) {
        if (sysex) { /* every status byte but a real-time one ends a SysEx */
            sysex = 0;
            if (b == 0xF7) {
                msg[msg_n++] = 0xF7;
                sysex_end();
                msg_n = 0;
                return ev_n;
            }
            if (msg_n) /* the bytes so far, as they came, without an F7 */
                sysex_end();
            if (din_rx_cut != 0xFF)
                din_rx_cut++;
        }
        msg[0] = b;
        msg_n = 1;
        if (b < 0xF0) { /* a channel message: 1 data byte for Cn and Dn, 2 for the rest */
            need = (b & 0xE0) == 0xC0 ? 1 : 2;
            return ev_n;
        }
        need = 0; /* system common ends running status */
        if (b == 0xF0)
            sysex = 1;
        else if (b == 0xF1 || b == 0xF3)
            need = 1;
        else if (b == 0xF2)
            need = 2;
        else { /* F6, the undefined F4 and F5, and an F7 outside a SysEx: one byte each */
            ev(CIN_SYSEX_END_1, b, 0, 0);
            msg_n = 0;
        }
        return ev_n;
    }
    if (sysex) {
        msg[msg_n++] = b;
        if (msg_n == 3) {
            ev(CIN_SYSEX_START, msg[0], msg[1], msg[2]);
            msg_n = 0;
        }
        return ev_n;
    }
    if (!need) { /* a data byte with no status to belong to */
        if (din_rx_stray != 0xFF)
            din_rx_stray++;
        return 0;
    }
    msg[msg_n++] = b;
    if (msg_n > need) {
        if (msg[0] < 0xF0) {
            ev(msg[0] >> 4, msg[0], msg[1], need == 2 ? msg[2] : 0);
            msg_n = 1; /* running status: the next data byte starts the same message again */
        } else {
            ev(need == 1 ? CIN_SYSCOM_2 : CIN_SYSCOM_3, msg[0], msg[1], need == 2 ? msg[2] : 0);
            need = 0;
            msg_n = 0;
        }
    }
    return ev_n;
}

void din_in_poll(void)
{
    uint8_t k, fill;
    __xdata uint8_t *e;
    if (!usb_config) { /* nobody to send to: what comes in is thrown away */
        rx_r = rx_w;
        parse_reset();
        return;
    }
    fill = (uint8_t)(rx_w - rx_r);
    if (fill > din_rx_peak)
        din_rx_peak = fill;
    for (k = 0; k < DIN_IN_PER_PASS; k++) {
        while (ev_i < ev_n) {
            e = din_ev[ev_i];
            if (!umidi_put(e[0], e[1], e[2], e[3]))
                return;
            ev_i++;
            din_rx_events++;
        }
        if (rx_r == rx_w)
            return;
        din_parse(rx_ring[rx_r]);
        rx_r++;
    }
}

uint8_t din_send(void)
{
    uint8_t n = cin_len[umidi_rx[0] & 0x0F], w = tx_w, i;
    if ((uint8_t)((DIN_TX_RING - 1) - ((uint8_t)(w - tx_r) & (DIN_TX_RING - 1))) < n) {
        din_tx_waits++;
        return 0;
    }
    for (i = 1; i <= n; i++) {
        tx_ring[w] = umidi_rx[i];
        w = (uint8_t)((w + 1) & (DIN_TX_RING - 1));
    }
    tx_w = w;
    din_tx_events++;
    if (!tx_busy) {
        tx_busy = 1;
        UART_KICK();
    }
    return 1;
}

void din_debug(void)
{
    uint8_t i;
    DBG.din_rx_bytes = din_rx_bytes;
    DBG.din_rx_events = din_rx_events;
    DBG.din_tx_bytes = din_tx_bytes;
    DBG.din_tx_events = din_tx_events;
    DBG.din_tx_waits = din_tx_waits;
    DBG.din_rx_dropped = din_rx_dropped;
    DBG.din_rx_stray = din_rx_stray;
    DBG.din_rx_cut = din_rx_cut;
    DBG.din_framing = din_framing;
    DBG.din_rx_peak = din_rx_peak;
    for (i = 0; i < 8; i++) {
        DBG.din_rx_last[i] = rx_last[i];
        DBG.din_tx_last[i] = tx_last[i];
    }
}
