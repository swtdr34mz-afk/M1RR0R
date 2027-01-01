# Draws the hint cards (data/cards). Needs Pillow and the Inter and Roboto Mono/DejaVu Sans Mono fonts.
import os
from PIL import Image, ImageDraw, ImageFilter, ImageFont
W, H = 1080, 2400
CY = (0, 214, 230); BG = (9, 11, 14); FG = (236, 242, 245); DIM = (150, 163, 172)
I = '/usr/share/fonts/opentype/inter/Inter-%s.otf'
def font(k, s): return ImageFont.truetype(I % k, s)
MONO = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf', 84)
T = {
 'plug': {'en': ('Plug in your phone', ['Use a USB data cable, not a charge-only one.', 'First time? On the phone open Settings > About phone and tap the build number 7 times. Then turn on USB debugging in the developer options.']),
          'de': ('Handy anstecken', ['Nimm ein USB-Datenkabel, kein reines Ladekabel.', 'Zum ersten Mal? Am Handy Einstellungen > Über das Telefon öffnen und 7-mal auf die Build-Nummer tippen. Dann in den Entwickleroptionen USB-Debugging einschalten.'])},
 'allow': {'en': ('Look at your phone', ['It asks whether to allow USB debugging.', 'Tick "Always allow from this computer", then tap Allow.']),
           'de': ('Schau auf dein Handy', ['Es fragt, ob USB-Debugging erlaubt ist.', '„Von diesem Computer immer zulassen“ ankreuzen, dann auf Zulassen tippen.'])},
 'chosen': {'en': ('Phone not connected', ['The phone you picked in the settings of this source is missing.', 'Plug it in or pick another one.']),
            'de': ('Handy nicht verbunden', ['Das Handy, das in den Einstellungen dieser Quelle gewählt ist, fehlt.', 'Steck es an oder wähl ein anderes.'])},
 'connecting': {'en': ('Connecting', ['The picture is on its way.']), 'de': ('Verbinde', ['Das Bild kommt gleich.'])},
 'failed': {'en': ('No picture', ['M1RR0R keeps trying.', 'The reason is in the settings of this source. Unplugging the phone and plugging it in again often helps.']),
            'de': ('Kein Bild', ['M1RR0R versucht es weiter.', 'Der Grund steht in den Einstellungen dieser Quelle. Oft hilft es, das Handy kurz ab- und wieder anzustecken.'])},
}
def wrap(d, t, f, w):
    out, line = [], ''
    for word in t.split():
        n = (line + ' ' + word).strip()
        if d.textlength(n, font=f) > w: out.append(line); line = word
        else: line = n
    return out + [line]
def icon(d, kind, cx, cy):
    # one phone, its mirror image in outline, and the kind's sign between or on it
    w, h = 250, 500
    d.rounded_rectangle((cx-w-36, cy-h/2, cx-36, cy+h/2), 40, outline=FG, width=9)
    d.rounded_rectangle((cx-w+50, cy-h/2+28, cx-122, cy-h/2+38), 5, fill=FG)
    for y in range(int(cy-h/2)+40, int(cy+h/2)-40, 34):   # the mirrored one, dashed
        d.line((cx+36, y, cx+36, y+18), fill=CY, width=9); d.line((cx+36+w, y, cx+36+w, y+18), fill=CY, width=9)
    for x in range(int(cx)+36+44, int(cx)+36+w-40, 34):
        d.line((x, cy-h/2, x+18, cy-h/2), fill=CY, width=9); d.line((x, cy+h/2, x+18, cy+h/2), fill=CY, width=9)
    a = cx-36-w/2
    if kind == 'plug':
        d.line((a, cy+h/2, a, cy+h/2+90), fill=CY, width=14); d.rounded_rectangle((a-34, cy+h/2+40, a+34, cy+h/2+110), 10, fill=CY)
    elif kind == 'allow':
        d.line((a-60, cy, a-15, cy+48, a+68, cy-52), fill=CY, width=20, joint='curve')
    elif kind == 'chosen':
        d.ellipse((a-42, cy-82, a+42, cy+2), outline=CY, width=16); d.line((a+31, cy-9, a+74, cy+40), fill=CY, width=18)
    elif kind == 'connecting':
        for i in (-1, 0, 1): d.ellipse((a+i*58-15, cy-15, a+i*58+15, cy+15), fill=CY)
    else:
        d.line((a-46, cy-46, a+46, cy+46), fill=CY, width=20); d.line((a-46, cy+46, a+46, cy-46), fill=CY, width=20)
out = os.path.join(os.path.dirname(__file__), '..', 'data', 'cards')
for kind, langs in T.items():
    for lang, (head, body) in langs.items():
        im = Image.new('RGB', (W, H), BG); d = ImageDraw.Draw(im)
        icon(d, kind, W/2, 800)
        y = 1240; f = font('Bold', 92)
        for l in wrap(d, head, f, W-160): d.text((W/2, y), l, font=f, fill=FG, anchor='ma'); y += 108
        y += 46; f = font('Regular', 46)
        for i, p in enumerate(body):
            for l in wrap(d, p, f, W-200): d.text((W/2, y), l, font=f, fill=FG if i == 0 else DIM, anchor='ma'); y += 64
            y += 34
        d.text((W/2, 2210), 'M1RR0R', font=MONO, fill=CY, anchor='ma')
        im.convert('RGBA').save(os.path.join(out, f'{kind}-{lang}.png'), optimize=True)
