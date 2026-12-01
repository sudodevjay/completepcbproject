/**
  ******************************************************************************
  * @file    bacnet.h
  * @brief   BACnet/IP server (ASHRAE 135 Annex J) on one W5500 UDP socket;
  *          runs on the UDP server when its protocol is BACnet/IP.
  *
  * Layers of one received datagram:
  *   BVLC  [0x81][function][length:2]          (Annex J, B/IP "link layer")
  *   NPDU  [0x01][control][DNET/SNET ...]       (clause 6, network layer)
  *   APDU  [type|flags][...service data...]     (clause 20, application layer)
  *
  * Services answered:
  *   Who-Is            -> I-Am (broadcast)
  *   Who-Has           -> I-Have (broadcast)
  *   ReadProperty, ReadPropertyMultiple, WriteProperty
  *   ReinitializeDevice (cold/warm start = reboot, password = web page password)
  * Anything else confirmed gets a Reject, so a client knows at once.
  * No segmentation: an answer longer than the client's max APDU gets an Abort
  * (clients such as YABE then read arrays element by element).
  ******************************************************************************
  */
#ifndef __BACNET_H
#define __BACNET_H

#include "main.h"

#define BACNET_SOCKET       4u          /* = SOCK_UDPS in net.h (4 KB buffers, see w5500.c) */
#define BACNET_MAX_APDU     1476u       /* largest APDU this device takes / sends (B/IP maximum) */

/* After w5500_init(). */
void bacnet_init(void);

/* Every main loop pass while the link is up. */
void bacnet_poll(void);

/* The link has (re)connected: announces the device with an I-Am. */
void bacnet_link_up(void);

#endif /* __BACNET_H */
