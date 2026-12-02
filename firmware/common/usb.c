#include "usb.h"
#include "desc.h"

uint8_t usb_config, usb_last_stall, usb_resets, usb_ep_fresh, usb_ep_resets;

/* Arms EP0 IN with n bytes from EP0BUF, then the sync delay, so that the BUSY
 * bit a following ep0_wait reads is already set (as stock, three nops after
 * the byte count). The host tests replace it to capture each packet, since
 * the mock has no core to empty the buffer. */
#ifndef EP0_ARM
#define EP0_ARM(n)                                                                                                     \
    do {                                                                                                               \
        EP0BCH = 0;                                                                                                    \
        EP0BCL = (n);                                                                                                  \
        SYNCDELAY;                                                                                                     \
    } while (0)
#endif

#define REQ_TYPE SETUPDAT[0]
#define REQ SETUPDAT[1]
#define VALUE_LO SETUPDAT[2]
#define VALUE_HI SETUPDAT[3]
#define INDEX_LO SETUPDAT[4]
#define INDEX_HI SETUPDAT[5]

static uint16_t wlength(void) { return SETUPDAT[6] | (uint16_t)SETUPDAT[7] << 8; }

static void ep0_wait(void)
{
    while (EP0CS & EPCS_BUSY)
        ;
}

/* Sends min(total, wLength) bytes of a descriptor in 64-byte packets. If type
 * is non-zero it replaces byte 1 (the descriptor type) on the way out, so one
 * config table serves as both CONFIGURATION and OTHER_SPEED_CONFIGURATION. */
static void ep0_send(const __code uint8_t *p, uint16_t total, uint8_t type)
{
    uint16_t want = wlength();
    uint16_t len = total < want ? total : want;
    uint8_t n, i, first = 1;
    for (;;) {
        n = len > EP0_SIZE ? EP0_SIZE : (uint8_t)len;
        ep0_wait();
        for (i = 0; i < n; i++)
            EP0BUF[i] = p[i];
        if (first && type && n >= 2)
            EP0BUF[1] = type;
        first = 0;
        EP0_ARM(n);
        p += n;
        len -= n;
        if (len == 0)
            break;
    }
    /* A full last packet does not end the data stage unless the host got
     * everything it asked for, so follow it with a zero-length packet. */
    if (n == EP0_SIZE && total < want) {
        ep0_wait();
        EP0_ARM(0);
    }
}

/* String descriptors are kept as ASCII and widened here; all fit one packet. */
static void ep0_send_string(const __code char *s)
{
    uint8_t n = 0, len;
    uint16_t want = wlength();
    ep0_wait();
    while (s[n]) {
        EP0BUF[2 + 2 * n] = (uint8_t)s[n];
        EP0BUF[3 + 2 * n] = 0;
        n++;
    }
    len = (uint8_t)(2 + 2 * n);
    EP0BUF[0] = len;
    EP0BUF[1] = 3;
    EP0_ARM(want < len ? (uint8_t)want : len);
}

static void ep0_send_bytes(uint8_t a, uint8_t b, uint8_t n)
{
    uint16_t want = wlength();
    ep0_wait();
    EP0BUF[0] = a;
    EP0BUF[1] = b;
    EP0_ARM(want < n ? (uint8_t)want : n);
}

static uint8_t high_speed(void) { return (USBCS & USBCS_HSM) != 0; }

/* The endpoint control/status register for an endpoint address, or 0 if the
 * endpoint does not exist. EP0 is handled by the callers. */
static volatile __xdata uint8_t *ep_cs(uint8_t ep)
{
    if (ep == EP_MIDI_OUT)
        return &EP2CS;
    if (ep == EP_MIDI_IN)
        return &EP6CS;
    return 0;
}

static void reset_toggle(uint8_t ep)
{
    TOGCTL = (ep & 0x0F) | ((ep & 0x80) ? TOGCTL_IO : 0);
    TOGCTL |= TOGCTL_R;
}

/* SET_CONFIGURATION 1 and SET_INTERFACE on interface 1 start the MIDI
 * endpoints fresh: both FIFOs emptied (the host NAKed meanwhile), DATA0, not
 * halted, and both of EP2's buffers given to the host. fx2lib's bulk loop does
 * the same in its set-interface handler. */
static void ep_reset(void)
{
    FIFORESET = FIFORESET_NAKALL;
    SYNCDELAY4;
    FIFORESET = EP_MIDI_OUT & 0x0F;
    SYNCDELAY4;
    FIFORESET = EP_MIDI_IN & 0x0F;
    SYNCDELAY4;
    FIFORESET = 0;
    SYNCDELAY4;
    EP2CS &= ~EPCS_STALL;
    EP6CS &= ~EPCS_STALL;
    reset_toggle(EP_MIDI_OUT);
    reset_toggle(EP_MIDI_IN);
    EP2_REARM();
    EP2_REARM();
    usb_ep_fresh = 1;
    usb_ep_resets++;
}

void usb_ep_init(void)
{
    /* A CPUCS hold resets the 8051, not the USB core: these keep whatever the
     * firmware before (stock) left in them, so set each one used. */
    REVCTL = 0;
    SYNCDELAY4;
    EP2FIFOCFG = 0;
    SYNCDELAY4;
    EP6FIFOCFG = 0;
    SYNCDELAY4;
    EP1OUTCFG &= ~EPCFG_VALID;
    SYNCDELAY4;
    EP1INCFG &= ~EPCFG_VALID;
    SYNCDELAY4;
    EP4CFG &= ~EPCFG_VALID;
    SYNCDELAY4;
    EP8CFG &= ~EPCFG_VALID;
    SYNCDELAY4;
    EP2CFG = EP2CFG_OUT_BULK_512_DOUBLE;
    SYNCDELAY4;
    EP6CFG = EP6CFG_IN_BULK_512_DOUBLE;
    SYNCDELAY4;
    ep_reset();
}

/* Returns 1 if handled (data, if any, already queued), 0 to stall. */
static uint8_t get_descriptor(void)
{
    uint8_t hs = high_speed();
    switch (VALUE_HI) {
    case 1:
        ep0_send(desc_device, DESC_DEVICE_LEN, 0);
        return 1;
    case 2:
        ep0_send(hs ? desc_hs_config : desc_fs_config, DESC_CONFIG_LEN, 2);
        return 1;
    case 3:
        if (VALUE_LO == 0)
            ep0_send(desc_langid, sizeof desc_langid, 0);
        else if (VALUE_LO < DESC_N_STRINGS)
            ep0_send_string(desc_strings[VALUE_LO]);
        else
            return 0;
        return 1;
    case 6:
        ep0_send(desc_qualifier, DESC_QUALIFIER_LEN, 0);
        return 1;
    case 7:
        ep0_send(hs ? desc_fs_config : desc_hs_config, DESC_CONFIG_LEN, 7);
        return 1;
    }
    return 0;
}

static uint8_t standard_request(void)
{
    uint8_t recip = REQ_TYPE & 0x1F;
    volatile __xdata uint8_t *cs;
    switch (REQ) {
    case 0: /* GET_STATUS */
        if (!(REQ_TYPE & 0x80))
            return 0;
        if (recip == 0 || (recip == 1 && usb_config && INDEX_LO < DESC_N_INTERFACES && !INDEX_HI)) {
            ep0_send_bytes(0, 0, 2); /* device: bus powered, no remote wakeup; interface: reserved 0 */
            return 1;
        }
        if (recip == 2) {
            if ((INDEX_LO & 0x7F) == 0) {
                ep0_send_bytes(0, 0, 2);
                return 1;
            }
            cs = ep_cs(INDEX_LO);
            if (!cs)
                return 0;
            ep0_send_bytes((*cs & EPCS_STALL) ? 1 : 0, 0, 2);
            return 1;
        }
        return 0;
    case 1: /* CLEAR_FEATURE */
    case 3: /* SET_FEATURE */
        if (recip == 2 && VALUE_LO == 0 && VALUE_HI == 0) { /* ENDPOINT_HALT */
            if ((INDEX_LO & 0x7F) == 0)
                return REQ == 1; /* clearing EP0's halt is a no-op; halting EP0 is not done */
            cs = ep_cs(INDEX_LO);
            if (!cs)
                return 0;
            if (REQ == 3)
                *cs |= EPCS_STALL;
            else {
                *cs &= ~EPCS_STALL;
                reset_toggle(INDEX_LO);
            }
            return 1;
        }
        /* DEVICE_REMOTE_WAKEUP is not offered, and TEST_MODE is not implemented. */
        return 0;
    case 6: /* GET_DESCRIPTOR */
        return (REQ_TYPE & 0x80) && recip == 0 && get_descriptor();
    case 8: /* GET_CONFIGURATION */
        if (!(REQ_TYPE & 0x80))
            return 0;
        ep0_send_bytes(usb_config, 0, 1);
        return 1;
    case 9: /* SET_CONFIGURATION */
        if (VALUE_LO > 1 || VALUE_HI)
            return 0;
        usb_config = VALUE_LO;
        if (usb_config)
            ep_reset();
        return 1;
    case 10: /* GET_INTERFACE: each interface has alternate setting 0 only */
        if (!(REQ_TYPE & 0x80) || !usb_config || INDEX_LO >= DESC_N_INTERFACES || INDEX_HI)
            return 0;
        ep0_send_bytes(0, 0, 1);
        return 1;
    case 11: /* SET_INTERFACE */
        if (!usb_config || INDEX_LO >= DESC_N_INTERFACES || INDEX_HI || VALUE_LO || VALUE_HI)
            return 0;
        if (INDEX_LO == 1)
            ep_reset();
        return 1;
    }
    /* SET_ADDRESS is answered by the core; SET_DESCRIPTOR, SYNCH_FRAME and
     * anything else are not supported. */
    return 0;
}

uint8_t usb_poll(void)
{
    uint8_t ok;
    if (USBIRQ & USBIRQ_URES) {
        FX2_CLEAR_IRQ(USBIRQ, USBIRQ_URES);
        usb_config = 0;
        usb_resets++;
    }
    if (!(USBIRQ & USBIRQ_SUDAV))
        return 0;
    FX2_CLEAR_IRQ(USBIRQ, USBIRQ_SUDAV); /* clear first: a SETUP arriving meanwhile sets it again */
    ok = (REQ_TYPE & 0x60) == 0 && standard_request();
    usb_last_stall = !ok;
    /* Writing 1 to HSNAK lets the status stage complete; STALL ends the request instead. */
    EP0CS |= ok ? EPCS_HSNAK : (EPCS_HSNAK | EPCS_STALL);
    return 1;
}

void usb_renumerate(void)
{
    usb_config = 0;
    USBCS |= USBCS_DISCON | USBCS_RENUM;
    delay_ms(1500); /* long enough for any host to notice the unplug */
    FX2_CLEAR_IRQ(USBIRQ, 0xFF); /* drop anything left over from the firmware that ran before */
    FX2_CLEAR_IRQ(EPIRQ, 0xFF);
    USBCS &= ~USBCS_DISCON;
}
