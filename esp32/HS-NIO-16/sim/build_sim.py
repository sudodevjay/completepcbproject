#!/usr/bin/env python3
"""Builds the PC simulator build/sim/io_sim.exe with zig cc (pip install ziglang).

    python sim/build_sim.py
    python sim/test_all.py
    (by hand: cd build/sim && io_sim.exe, web page http://127.0.0.1:8080/)

The firmware modules in main/ are compiled unchanged. sim/stub/ stands in for
the ESP-IDF headers (drivers, NVS, lwIP -> Winsock); sim_hw.c plays the
KC868-A16 v3 hardware (PCF8574, ADC, UART), sim_main.c the Ethernet start and
the main loop.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "sim")

FIRMWARE = ["util", "settings", "eeprom", "io", "rs485", "sock", "cmd", "modbus",
            "net", "mqtt", "http", "bacnet", "bacnet_enc", "bacnet_obj"]
SIM = ["sim_main", "sim_hw"]

os.makedirs(OUT, exist_ok=True)

# the web page under the same symbols EMBED_TXTFILES gives it on the board
# (main/webpage.h): the file, a 0, then the end label
page = os.path.join(ROOT, "web", "index.html").replace("\\", "/")
wp = os.path.join(OUT, "sim_webpage.c")
with open(wp, "w") as f:
    f.write(r'__asm__(".section .rdata,\"dr\"\n"' + "\n"
            r'        ".globl _binary_index_html_start\n_binary_index_html_start:\n"' + "\n"
            r'        ".incbin \"%s\"\n.byte 0\n"' % page + "\n"
            r'        ".globl _binary_index_html_end\n_binary_index_html_end:\n");' + "\n")

srcs = [os.path.join(ROOT, "main", f + ".c") for f in FIRMWARE] + \
       [os.path.join(ROOT, "sim", f + ".c") for f in SIM] + [wp]
cmd = [sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu",
       "-std=gnu11", "-O1", "-g", "-Wall", "-Wno-unused-function", "-Wno-date-time",
       "-Wno-incompatible-pointer-types", "-Wno-pointer-sign", "-Wno-tautological-constant-out-of-range-compare",
       "-Wno-type-limits", "-Wno-unused-command-line-argument",
       "-DSIM_HOST",
       "-I" + os.path.join(ROOT, "sim", "stub"),    # first: stand-ins for the ESP-IDF headers
       "-I" + os.path.join(ROOT, "sim"),
       "-I" + os.path.join(ROOT, "main"),
       *srcs, "-lws2_32", "-lwinmm", "-o", os.path.join(OUT, "io_sim.exe")]
r = subprocess.run(cmd)
print("built", os.path.join(OUT, "io_sim.exe") if r.returncode == 0 else "FAILED")
sys.exit(r.returncode)
