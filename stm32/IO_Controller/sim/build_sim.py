#!/usr/bin/env python3
"""Builds the PC simulator build/sim/io_sim.exe with zig cc (pip install ziglang).

    python sim/build_sim.py
    cd build/sim && io_sim.exe        (web page: http://127.0.0.1:8080/)

The firmware modules are compiled unchanged with -DSIM_HOST; sim/ replaces the
W5500, the EEPROM and the CMSIS core header.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "sim")

FIRMWARE = ["util", "settings", "io", "cmd", "modbus", "net", "mqtt", "http",
            "webpage", "rs485", "bacnet", "bacnet_enc", "bacnet_obj"]
SIM = ["sim_main", "sim_w5500", "sim_eeprom"]

os.makedirs(OUT, exist_ok=True)
srcs = [os.path.join(ROOT, "Core", "Src", f + ".c") for f in FIRMWARE] + \
       [os.path.join(ROOT, "sim", f + ".c") for f in SIM]
cmd = [sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu",
       "-std=gnu11", "-O1", "-g", "-Wall", "-Wno-unused-function",
       "-Wno-date-time", "-DSIM_HOST", "-DSTM32F401xE",
       "-I" + os.path.join(ROOT, "sim"),            # first: sim core_cm4.h / stm32f4xx.h
       "-I" + os.path.join(ROOT, "Core", "Inc"),
       "-I" + os.path.join(ROOT, "Drivers", "CMSIS", "Device", "ST", "STM32F4xx", "Include"),
       *srcs, "-lws2_32", "-lwinmm", "-o", os.path.join(OUT, "io_sim.exe")]
r = subprocess.run(cmd)
print("built", os.path.join(OUT, "io_sim.exe") if r.returncode == 0 else "FAILED")
sys.exit(r.returncode)
