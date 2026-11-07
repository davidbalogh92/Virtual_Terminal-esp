#!/usr/bin/env python3
"""Indulóképernyő kép előállítása: splash.html -> 1024x600 RGB565 nyers kép (main/assets/splash.rgb565).

A verziószámot nem a kép tartalmazza, azt a firmware írja rá (main.cpp).
Használat:  python3 tools/splash/make_splash.py
Kell hozzá: playwright (chromium) és Pillow.
"""
import pathlib
import struct

from PIL import Image
from playwright.sync_api import sync_playwright

ROOT = pathlib.Path(__file__).resolve().parents[2]
HTML = ROOT / "tools/splash/splash.html"
PNG = ROOT / "tools/splash/splash.png"
OUT = ROOT / "main/assets/splash.rgb565"

with sync_playwright() as p:
    browser = p.chromium.launch()
    page = browser.new_page(viewport={"width": 1024, "height": 600}, device_scale_factor=1)
    page.goto(HTML.as_uri())
    page.screenshot(path=str(PNG), clip={"x": 0, "y": 0, "width": 1024, "height": 600})
    browser.close()

image = Image.open(PNG).convert("RGB")
data = bytearray()
for r, g, b in image.getdata():
    data += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
OUT.write_bytes(data)
print(f"{OUT}: {len(data)} bájt")
