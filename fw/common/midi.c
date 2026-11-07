/*
 * MIDI (midi.h), written from stock v8's code (FIRMWARE_NOTES 10.21):
 *
 *   uart_init 0x0D0E   timer 2 reload 0xFFE8, T2CON 0x34, SCON0 0x50,
 *                      ES0 and PS0 set
 *   ISR 0x0E04         TI: clears the send-busy flag; RI: the byte into the
 *                      ring, the MIDI-pending flag set
 *   send 0x0D83        waits for the busy flag, sets it, writes SBUF0
 *   copy 0x0D98        up to 61 bytes out of the ring
 *   report 0x071C      06 <port> <n> <bytes>, EP1INBC = 3 + n
 *   07 0x094E          port 0: sends n bytes; replies 07 <port> <count>
 *
 * The ring is single-producer single-consumer: the ISR alone writes midi_w,
 * the main loop alone writes midi_r, each a byte, so neither side needs
 * interrupts off (stock turns them off while copying). Stock's pending flag
 * is midi_w != midi_r here.
 */
#include "midi.h"
#include "fx2regs.h"

__xdata uint8_t midi_ring[MIDI_RING];
volatile __xdata uint8_t midi_w;
__xdata uint8_t midi_r;
static volatile __xdata uint8_t tx_busy; /* a byte is leaving; the ISR clears it on TI */
volatile __xdata uint16_t midi_rx_bytes;
volatile __xdata uint8_t midi_rx_dropped;
__xdata uint16_t midi_tx_bytes, midi_reports;
__xdata uint8_t midi_tx_timeouts;

/* Polls of the busy flag before a send gives up: about 2 ms on the FX2 at
 * 24 MHz (a poll is about 16 instruction cycles of 167 ns; estimated, not
 * measured). One byte takes 320 us at 31,250 baud. */
#define TX_WAIT 800

#ifdef FX2_HOST_TEST
void host_uart_tx(uint8_t b); /* the tests see every byte sent and play TI */
#define UART_TX(b) host_uart_tx(b)
#else
#define UART_TX(b) (SBUF0 = (b))
#endif

void midi_init(void)
{
    midi_w = 0;
    midi_r = 0;
    tx_busy = 0;
    midi_rx_bytes = 0;
    midi_rx_dropped = 0;
    midi_tx_bytes = 0;
    midi_reports = 0;
    midi_tx_timeouts = 0;
    /* Timer 2 as the baud generator: CLKOUT / (32 * (65536 - RCAP2)), so
     * 24 MHz / (32 * 24) = 31,250 baud. Stock writes the reload twice; once
     * is enough. Stock also writes TMOD 0x22 and CKCON 0xF7: TMOD's timers 0
     * and 1 are not the baud source (and timer 0 is the splash's), and CKCON's
     * low bits are the MOVX stretch, 7 on stock, which would make every MOVX
     * three times slower here; so only its timer-clock bits are copied. */
    TL2 = 0;
    TH2 = 0;
    RCAP2H = 0xFF;
    RCAP2L = 0xE8;
    CKCON |= CKCON_T1M_T2M;
    T2CON = T2CON_BAUD;
    SCON0 = SCON0_MODE1_REN; /* TI and RI clear */
    PS0_SET();
    ES0_SET(); /* EA comes on in inputs_init, as on stock */
}

void midi_isr(void) __interrupt(4)
{
    uint8_t w, n;
    if (SCON0_GET(TI)) {
        tx_busy = 0;
        SCON0_CLR(TI);
    }
    if (SCON0_GET(RI)) {
        w = midi_w;
        n = w + 1;
        if (n == MIDI_RING)
            n = 0;
        if (n != midi_r) {
            midi_ring[w] = SBUF0;
            midi_w = n;
            midi_rx_bytes++;
        } else if (midi_rx_dropped != 0xFF)
            midi_rx_dropped++;
        SCON0_CLR(RI);
    }
}

uint8_t midi_report(uint8_t port)
{
    uint8_t n = 0, r = midi_r;
    while (n < MIDI_REPORT_MAX && r != midi_w) {
        EP1INBUF[3 + n] = midi_ring[r];
        if (++r == MIDI_RING)
            r = 0;
        n++;
    }
    midi_r = r;
    EP1INBUF[0] = 0x06;
    EP1INBUF[1] = port;
    EP1INBUF[2] = n;
    EP1INBC = 3 + n;
    SYNCDELAY;
    midi_reports++;
    return 3 + n;
}

uint8_t midi_cmd_write(void)
{
    uint8_t i = 0, n;
    uint16_t spin;
    EP1INBUF[1] = EP1OUTBUF[1];
    if (!EP1OUTBUF[1]) {
        n = EP1OUTBUF[2];
        if (n > MIDI_REPORT_MAX)
            n = MIDI_REPORT_MAX;
        for (; i < n; i++) {
            for (spin = TX_WAIT; tx_busy;)
                if (!--spin) {
                    if (midi_tx_timeouts != 0xFF)
                        midi_tx_timeouts++;
                    break;
                }
            tx_busy = 1;
            UART_TX(EP1OUTBUF[3 + i]);
            midi_tx_bytes++;
        }
    }
    EP1INBUF[2] = i;
    return 3;
}
