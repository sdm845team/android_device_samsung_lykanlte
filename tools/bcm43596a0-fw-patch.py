#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

"""Adds host SAE support to the BCM43596a0 9.96.18 STA firmware.

The patch code is appended at the old end of the RAM image, before the FWID trailer:
  ioctl 0x5AE0: returns {"SAEH", 5}
  ioctl 0x5AE1: sends a host-built Authentication frame
  RSNE scan parser: an SAE BSS gets a PSK AKM, so the firmware joins it as PSK with the host RSNE

Usage: bcm43596a0-fw-patch.py <stock blob> <output>
"""
import hashlib
import sys

RAM_BASE = 0x160000
OLD_END = 0x1F1190
STOCK_SHA1 = "1caca4e97564f900b1cc195289d12639279dfb4d"
PATCHED_SHA1 = "8145a440c734a4c39c06d5ace80f006eab13ad93"

PATCH = bytes.fromhex(
    "f0b585b014460a460a99054645f6e120824208d045f6e020824209d1082b10da"
    "6ff00d0015e0102b15da6ff0170010e00a9111462846224605b0bde8f04047f6"
    "35be44f253110520c4f64501c4e90010002005b0f0bda2896ff0170040f2dc57"
    "ba42f6d8103b9342f3d3284678f606fd28b30646a08904a9a21d06f18e030291"
    "cde900202846b021224652f6e3fbc8b1074696f8440087f825000020786304f1"
    "1001a289049810f679fd284631463a4658f6a0f8002818bf4ff0ff30c9e76ff0"
    "1d00c6e76ff01a00c3e7d4d42de9f04190460d46b7f7b4fe60b96b78082b09d3"
    "697aa3f108022c7a8e0246ea8407b91c8a4201d2bde8f081e919cd7a8a7a52ea"
    "0522f7d0df1b0a3f042ff3d3a700db1b9b1b00250e3b01eb8506377b47b9777b"
    "0f2f05d1b77bac2f04bff77b082f07d001359542ded21f1f032b3b46ebd8d9e7"
    "98f88a1051b108f18b020b4612f8017b022fcfd0013bf9d10329cbd808eb0102"
    "0223013188f88a1082f88b30bde8f081037843b943780f2b05d18378ac2b04bf"
    "c378082b01d012f629bb80200860012070470000000000000000000000000000"
)

EDITS = [
    (0x16262A, "8ef017fe"),  # RSNE parser: BL ROM parse -> saep_rsn_parse
    (0x16265A, "8ef051fe"),  # RSNE parser: BL wpa_akm2WPAauth -> saep_akm2auth
    (0x1B44BC, "30131f00"),  # heap start -> after the patch
    (0x1B52AC, "30131f00"),  # FWID trailer address -> after the patch
    (0x1C2968, "91111f00"),  # wlc_ioctl -> saep_ioctl_hook
]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.rstrip().rsplit("\n", 1)[1])
    stock = open(sys.argv[1], "rb").read()
    if hashlib.sha1(stock).hexdigest() != STOCK_SHA1:
        sys.exit("not the stock firmware")

    split = OLD_END - RAM_BASE
    head = bytearray(stock[:split])
    for addr, new in EDITS:
        off = addr - RAM_BASE
        head[off:off + 4] = bytes.fromhex(new)
    out = bytes(head) + PATCH + stock[split:]

    if hashlib.sha1(out).hexdigest() != PATCHED_SHA1:
        sys.exit("patched image checksum mismatch")
    open(sys.argv[2], "wb").write(out)


if __name__ == "__main__":
    main()
