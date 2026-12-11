#!/usr/bin/env python3
"""Embed assets/huanmie_logo.png without a runtime filesystem dependency."""
from pathlib import Path
root=Path(__file__).resolve().parents[1]
data=(root/'assets/huanmie_logo.png').read_bytes()
lines=['#pragma once','// Generated from assets/huanmie_logo.png by tools/embed_brand.py.',
       'inline constexpr unsigned char huanmie_logo_data[]={']
lines += ['    '+','.join(f'0x{x:02x}' for x in data[i:i+16])+',' for i in range(0,len(data),16)]
lines += ['};','']
(root/'assets/huanmie_logo.h').write_text('\n'.join(lines))
