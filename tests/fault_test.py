#!/usr/bin/env python3
"""Inject faults into the running ECU stack: kill ABS, then stall the engine ECU. Run in WSL."""
import socket, struct, time
tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
def fault(ecu, kind, ms=60): tx.sendto(struct.pack("<IIII", 0x31435341, kind, ecu, ms), ("127.0.0.1", 5005))
fault(1, 1); time.sleep(2.0); fault(0, 2, 150); time.sleep(5)
