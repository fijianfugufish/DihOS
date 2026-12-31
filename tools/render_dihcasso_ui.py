"""Render host UI geometry snapshots using the packaged PSF font and RGBA icons.

These are host previews, not Hyper-V screenshots.
"""
from pathlib import Path
import json
import struct
from functools import lru_cache
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/dihcasso-ui'
FONT = ROOT / 'build/hyperv-assets/OS/System/Fonts/Solarize.psf'
data = FONT.read_bytes()
magic, _, offset, _, count, size, height, width = struct.unpack('<8I', data[:32])
assert magic == 0x864AB572
glyphs = []
for code in range(count):
    glyph = Image.new('L', (width, height))
    for y in range(height):
        for x in range(width):
            bit = data[offset + code*size + y*((width+7)//8) + x//8] & (128 >> (x % 8))
            if bit:
                glyph.putpixel((x, y), 255)
    box = glyph.getbbox()
    glyphs.append(glyph.crop((box[0], 0, box[2], height)) if box else None)


def scaled(value, scale):
    tenths = ((scale & 0x7fffffff)*10 + 512)//1024 if scale & 0x80000000 else 10+scale-1
    return max(1, (value*max(1, tenths)+5)//10)


@lru_cache(maxsize=1024)
def glyph_for(char, scale):
    code = ord(char)
    glyph = glyphs[code] if code < count else glyphs[ord('?')]
    if glyph is None:
        return None, scaled(width//2 if char == ' ' else width, scale)
    advance = scaled(glyph.width, scale)
    target_h=scaled(height,scale)
    tenths=((scale&0x7fffffff)*10+512)//1024 if scale&0x80000000 else 10+scale-1
    if tenths%10==0:
        return glyph.resize((advance,target_h),Image.Resampling.NEAREST),advance
    # Match the production PSF rasterizer's exact area coverage.
    result=Image.new('L',(advance,target_h));area=glyph.width*glyph.height
    for dy in range(target_h):
        y0,y1=dy*glyph.height,(dy+1)*glyph.height
        for dx in range(advance):
            x0,x1=dx*glyph.width,(dx+1)*glyph.width;coverage=0
            for sy in range(y0//target_h,min(glyph.height,(y1+target_h-1)//target_h)):
                wy=min(y1,(sy+1)*target_h)-max(y0,sy*target_h)
                for sx in range(x0//advance,min(glyph.width,(x1+advance-1)//advance)):
                    wx=min(x1,(sx+1)*advance)-max(x0,sx*advance)
                    coverage+=wx*wy*glyph.getpixel((sx,sy))
            result.putpixel((dx,dy),(coverage+area//2)//area)
    return result,advance


def text(image, value, x, y, color, scale, align=0, spacing=0):
    for line in value.split('\n'):
        parts = [glyph_for(c, scale) for c in line]
        length = sum(advance for _, advance in parts)
        cursor = x - length//2 if align == 1 else x-length if align == 2 else x
        for glyph, advance in parts:
            if glyph is not None:
                image.paste(color, (cursor, y), glyph)
            cursor += advance
        y += scaled(height, scale)+spacing


for path in OUT.glob('*.json'):
    scene = json.loads(path.read_text())
    if 'nodes' not in scene:
        continue
    image = Image.new('RGB', (scene['width'], scene['height']), '#202329')
    draw = ImageDraw.Draw(image)
    for node in sorted(scene['nodes'], key=lambda n: n['z']):
        x, y, w, h = [node[k] for k in ('x', 'y', 'w', 'h')]
        color = f'#{node["color"]:06x}'
        if node['kind'] in (0, 3):
            alpha = node.get('alpha', 255)
            if alpha:
                if alpha == 255:
                    draw.rectangle((x, y, x+w-1, y+h-1), fill=color, outline='#434b56')
                else:
                    overlay = Image.new('RGBA', image.size)
                    ImageDraw.Draw(overlay).rectangle((x, y, x+w-1, y+h-1), fill=(*bytes.fromhex(color[1:]), alpha))
                    image.paste(overlay, (0, 0), overlay)
            if node.get('outline_width'):
                draw.rectangle((x, y, x+w-1, y+h-1), outline=f'#{node["outline"]:06x}', width=node['outline_width'])
            if node['text']:
                sy = y + ((h-scaled(height, node['scale']))//2 if node['kind'] == 3 else 4)
                text(image, node['text'], x+8 if node['kind'] == 3 else x+4, sy, '#ebf0f6', node['scale'])
        elif node['kind'] == 1:
            text(image, node['text'], x, y, color, node['scale'], node['align'], node.get('line_spacing', 0))
        elif node['kind'] == 2 and 'image' in node:
            bitmap = Image.open(OUT / node['image']).convert('RGBA')
            bitmap = bitmap.resize((w, h), Image.Resampling.BILINEAR)
            image.paste(bitmap, (x, y), bitmap)
    image.save(path.with_suffix('.png'))
    print(path.with_suffix('.png').relative_to(ROOT))
