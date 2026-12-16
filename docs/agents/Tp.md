# Tp.md - TP side

Part of `AGENTS.md`.

Purpose: sending, acknowledgements, bus monitor and timestamps - everything that touches the bus (`src/TPUsb/TpLink`).

Documents: 03_02_02 Twisted Pair 1 v01.03.03, 03_06_03 EMI_IMI v01.04.02, data sheets NCN5130 and TP-UART 2 (not in the repository).

## Sending

- `TpLink::handOver()` is the only place that gives a telegram to the library.
- Standard frame up to 15 octets, extended frame above that and on request.
- If nobody acknowledges, the chip repeats three times, then the negative confirmation comes.
- If nothing progresses for 3 s, the bus counts as faulty: all orders are discarded without confirmation, and the library is created anew. Otherwise it would send the old telegram once the bus returns.

## Acknowledgements

Telegrams to the own address and broadcasts are acknowledged (03_02_02 §2.4.2 p. 38), group telegrams are not: a test interface should not hide missing receivers. `TPUSB_ACK_GROUPS=1` acknowledges them too (optional, 06 Profiles p. 105 row 3.1.2).

Therefore the chip normally does **not** get the own address: with an address set it acknowledges every group telegram on its own (NCN5130 p. 36, TP-UART 2 §3.2.3.1.7). The decision is made by the callback `acknowledge()` instead.

## Bus monitor

It is switched on with operating mode 01h. There is then neither L_Data.req nor L_Data.con (03_06_03 Table 13 p. 98), and the chip itself stays silent.

L_Busmon.ind carries the additional infos 03h (status) and 04h (timestamp) (p. 96-98). Acknowledgements come as a separate message with one octet. The lost bit shows a gap, the F bit an invalid frame.

**Timestamp:** clock 1 µs, meant is the end of the control byte (p. 98). The library delivers telegrams without time, so it is calculated back, under the ASSUMPTION of octets without gaps; accurate to about 1 ms. The extended timestamp (06h) does not exist.
