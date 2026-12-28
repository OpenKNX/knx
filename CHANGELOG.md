# Changelog

## v1dev (replace this with version and date when releasing to v1)

- Fix: the ESP8266 platform builds again. `EspPlatform` takes a `TPUart::Interface::Abstract*` instead of a `HardwareSerial*` like `Esp32Platform`, the default constructor no longer sets `KNX_SERIAL` (broken since the new TPUart implementation)
- Fix: no false "endPacket fail" message from `sendBytesUniCast` on ESP8266
- Fix: malformed property requests could crash or hang the device, on the bus and over IP (device management). Requests that are too short are now ignored
- Fix: property reads that do not fit into one telegram are answered with 0 elements, writes with too little data no longer change the property
- Fix: writing to element 0 of a property could reset the individual address to 0.0.0
- Fix: a routing count (hop count) written by ETS now takes effect
- Fix: smaller property fixes: extended property description, programming mode, order number, default values
- `GroupObject` has no virtual destructor anymore. This saves 4 bytes of heap for each group object (12 -> 8 bytes with `SMALL_GROUPOBJECT` on 32 bit platforms)

## v2.5.0 - 2026-12-22

- Update TPUart dependency to version 2.1.0 and use the new 2.x API directly (no `KOMPAT` layer): `TpUartDataLinkLayer` calls `begin(BcuType)`, `loop()`, `registerFrameCallback()`, `isBusMonitor()` and `pushTransmitQueue(const uint8_t*, size_t)`; the acknowledge callback returns `TPUart::AckType`
- Change: `TPUart::DataLinkLayer` is created on first access (`getTPUart()`, `enabled()`), because it needs its interface at construction. The interface must be set on the platform before the first access (before `getTPUart()` / `enabled()`, i.e. before `knx.start()`)
- Fix: telegrams flagged invalid by TPUart (CRC error, truncated) are no longer passed to the stack, and a TX confirmation is only positive without BCU NACK
- Fix: RP2040 with W5500 sent no routing multicast (TP -> IP) in networks without a default gateway. The multicast is now sent on the KNX interface with TTL 16 (default of `PID_TTL`, before 255)
- Remove the knxprod files from `examples/knx-demo`. The xml files stay

## v2.4.0 - 2026-08-14

- Update TPUart dependency to version 1.1.0
- Fix: memory leak of `TPUart::Frame` on discarded TP frames. The frame was not deleted when the transmit queue was full or when the BCU was not connected / in busmonitor mode
- Fix: memory leak in the cEMI server on a negative `M_PropRead` response. The buffer allocated by `propertyValueRead()` was only freed on the positive path, so reading an unknown PID (e.g. during an ETS property scan) leaked it
- Fix: `uniqueSerialNumber()` returned no unique id on RP2350. Use `pico_get_unique_board_id()`, this  is compatible to previous implementation:
  - For RP2040 it will return the same serial as `flash_get_unique_id()` in old implementation
  - For RP2350 it uses an OTP-based unique chip ID
- deactivate by default not KNX-Standard compatible 'Tunnel-Optimization" which reduces traffic on TP (can be used with compiler option KNX_TUNNELING_NO_TUNNEL_PA_ON_TP and KNX_TUNNELING_STRICT_TOPOLOGY)
- refactor KNX IP Tunneling
- the Device Management Connection is now handled independently of Tunnel Connections and do not consume a Tunnel PA anymore
  new compiler option KNX_TUNNELING_DEVMGMT (default = 1) to set the number of available Device Management Connections
- new Compiler Option KNX_ROUTING_BC_DC: Unicast packets from the device itself is sent to both interfaces (IP and TP in case of 0x091A)
- change default PID_MAX_APDU_LENGTH_ROUTER from 220 to 254
- fix broken ConfigReq Responses
- fix programming application when FlashTablesInvalid for 0x091A
- add GroupObject::valueCompareTime() to send a GroupObject only when value changed or after some time without sending

## v2.3.1 - 2026-03-04

- Hotfix: DPT16 was not correctly handled for uninitialized KOs

## v2.3.0 - 2026-01-28
- Fix Define for 'DPT_FlowRate_m3/h'
- Enhance multicast initialization logging
- Allow write to hidden KO for DPT of size > 1 Byte
- Add function paramString to access string parameters
- Update TPUart dependency to version 1.0.4


## v2.2.2 - 2025-10-21
- Fix: DPT subgroup 0 handling

## v2.2.1 - 2025-08-22
- Fix: Distinguish between tunnel and TP PAs when reading PID_ADDITIONAL_INDIVIDUAL_ADDRESSES. This resulted in a failed PA assignment for 0x091A devices with KNX_TUNNELING
- Fix: set repeat correctly in DataLinkLayer when sending to other mediums as TP (https://github.com/OpenKNX/knx/issues/40)
- Fix: `dataConReceived` is not suppressed anymore. This prevented sending device reset telegrams.
- Fix: Update TPUart lib to 1.0.2
- Fix: Add individual address handling in TpUartDataLinkLayer
- Fix: [Unload application was not permanent](https://github.com/thelsing/knx/issues/144)
- Extend documentation for KO-state

## V2.2.0 - 2025-07-04
- Fix [#30](https://github.com/OpenKNX/knx/pull/30): Unexpected behaviour of `GroupObject` on failed conversion to DPT
  - `GroupObject::value[No]SendCompare(..)` resulted in value 0 (and returned change based on this value)
  - `GroupObject::valueNoSend(..)` updated state from unitialized to OK, without updating the value
  - `GroupObject::value(..)` wrote to GA without setting the KO value
- Extension [#30](https://github.com/OpenKNX/knx/pull/30): Return successful conversion to DPT on values update operations in `GroupObject` (changed result-type of some methods from `void` to `bool`) 
- only set pinMode of Prog button pin if valid (PROG_BUTTON_PIN >= 0)
- Strings are now \0 terminated in group objects (#25)
- change defines in the rp2040 plattform for LAN / WLAN usage to KNX_IP_LAN or KNX_IP_WIFI, remove KNX_IP_GENERIC
- better Routing and Tunneling support
- add DPT 27.001
- increase device object api version to 2 (invalidation of knx flash data stored by older versions)
- add #pragma once to Arduino plattform to allow derived plattforms
- change esp32 plattform to use KNX_NETIF
- remove examples to deprecated plattforms, update remaining examples
- use tpuart library (https://github.com/OpenKNX/tpuart)

## V2.1.2 - 2024-12-09
- adds unicast auto ack

## V2.1.1 - 2024-09-16
- fix minor bug in TP-Uart Driver (RX queue out of boundary)

## V2.1.0 - 2024-07-03
- complete rework of the TPUart DataLinkLayer with support interrupt-based handling and optimized queue handling
- added DMA support for RP2040 platform
- fix some issues with continous integration causing github actions to fail
- added rp2040 plattform to knx-demo example
- added bool GroupObject::valueCompare method for only sending the value when it has changed 

## V2.0.0 - 2024-02-13
- first OpenKNX version
