#!/usr/bin/env python3
"""Complete Compressor faceplate v2 artboards (Design canvas). gen2.py <model> writes root/project/<file>."""
import math, sys
SAL, SALDK, YEL, INK, WHITE = '#FEA993', '#EE917B', '#FDE6B0', '#3A302C', '#FFFFFF'
W, H = 1000, 784
PEG = '/_blob/5d9931b729eda03f3ac08e49387973d7'
FILES = {'1176': 'M1176.dc.html', 'LA2A': 'LA2A.dc.html', 'LA3A': 'LA3A.dc.html', '670': 'F670.dc.html',
         'TG': 'TG.dc.html', '33609': 'Main.dc.html', 'CLEAN': 'Clean.dc.html'}
KX = (180, 500, 820)            # INPUT, OUTPUT, VU centres
KY = 310

def pt(cx, cy, R, a):
    r = math.radians(a); return cx + R * math.sin(r), cy - R * math.cos(r)
def arc(cx, cy, R, a0, a1):
    x0, y0 = pt(cx, cy, R, a0); x1, y1 = pt(cx, cy, R, a1)
    return f'M{x0:.1f},{y0:.1f} A{R},{R} 0 {1 if a1 - a0 > 180 else 0} 1 {x1:.1f},{y1:.1f}'
def svgopen(size, left, top, label):
    return (f'<svg width="{size}" height="{size}" viewBox="0 0 {size} {size}" style="position: absolute; left: {left:.0f}px; top: {top:.0f}px" '
            f'role="img" aria-label="{label}" font-family="DM Sans, sans-serif" text-anchor="middle" fill="{INK}" stroke-linecap="round">')
def div(left, top, w, s, size=11, weight=700, ls=2, op=None, align='center', color=None):
    o = f'; opacity: {op}' if op is not None else ''
    c = f'; color: {color}' if color else ''
    return (f'<div style="position: absolute; left: {left:.0f}px; top: {top:.0f}px; width: {w:.0f}px; text-align: {align}; '
            f'font-size: {size}px; font-weight: {weight}; letter-spacing: {ls}px{o}{c}">{s}</div>')

def knob(cx, cy, kind, frac, name, readout, labels=(), bipolar=False, dots=0, aria=None):
    """kind: big (body 88), mid (body 34), small (body 25). labels: (frac, text)."""
    size, body, track, tw, lr, fs, sw = {'big': (260, 88, 102, 8, 120, 12, 3), 'large': (220, 56, 68, 7, 90, 12, 3), 'mid': (180, 44, 55, 6, 76, 11, 2.8),
                                         'mid2': (150, 34, 43, 6, 62, 11, 2.6), 'small': (130, 28, 36, 5, 52, 10, 2.4)}[kind]
    c = size / 2; va = -135 + 270 * frac
    s = [svgopen(size, cx - c, cy - c, aria or f'{name} {readout}'),
         f'<path d="{arc(c, c, track, -135, 135)}" stroke="{SALDK}" stroke-width="{tw}" fill="none"></path>']
    a0 = 0 if bipolar else -135
    if abs(va - a0) > .5:
        lo, hi = sorted((a0, va)); s.append(f'<path d="{arc(c, c, track, lo, hi)}" stroke="{WHITE}" stroke-width="{tw}" fill="none"></path>')
    elif bipolar:
        x, y = pt(c, c, track, 0); s.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{tw / 2 + .5}" fill="{WHITE}"></circle>')
    for i in range(dots):
        x, y = pt(c, c, track + tw + 4, -135 + 270 * i / (dots - 1))
        s.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="1.4" fill-opacity=".45"></circle>')
    for f, lab in labels:
        a = -135 + 270 * f
        if kind != 'big' and abs(a) > 120: a = math.copysign(124, a)      # ends tucked up, clear of the name below
        x, y = pt(c, c, lr, a)
        s.append(f'<text x="{x:.1f}" y="{y + fs * .36:.1f}" font-size="{fs}" font-weight="600" fill-opacity="0.72">{lab}</text>')
    s.append(f'<circle cx="{c}" cy="{c}" r="{body}" fill="{WHITE}"></circle>')
    x1, y1 = pt(c, c, body * .42, va); x2, y2 = pt(c, c, body * .8, va)
    s.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{INK}" stroke-width="{sw}"></line></svg>')
    if kind == 'big':
        s.append(div(cx - 100, cy + 122, 200, name, 14, 700, 2.6))
        s.append(div(cx - 100, cy + 142, 200, readout, 12, 600, 0, .72))
    else:
        ny = cy + (body + 22)
        s.append(div(cx - 70, ny, 140, name, 11, 700, 2))
        if readout: s.append(div(cx - 70, ny + 15, 140, readout, 11, 600, 0, .72))
    return '\n'.join(s)

def rowknob(cx, cy, frac, name, aria, side='right'):
    """A small knob in the controls row, its name to its right."""
    va = -135 + 270 * frac
    s = [f'<svg width="48" height="48" viewBox="0 0 48 48" style="position: absolute; left: {cx - 24:.0f}px; top: {cy - 24:.0f}px" role="img" aria-label="{aria}" stroke-linecap="round">',
         f'<path d="{arc(24, 24, 19, -135, 135)}" stroke="{SALDK}" stroke-width="4" fill="none"></path>']
    if frac > .002: s.append(f'<path d="{arc(24, 24, 19, -135, va)}" stroke="{WHITE}" stroke-width="4" fill="none"></path>')
    x1, y1 = pt(24, 24, 5.6, va); x2, y2 = pt(24, 24, 11.2, va)
    s.append(f'<circle cx="24" cy="24" r="14" fill="{WHITE}"></circle><line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{INK}" stroke-width="2.2"></line></svg>')
    if side == 'left': s.append(div(cx - 27 - 70, cy - 7, 70, name, 11, 700, 1.6, align='right'))
    else: s.append(div(cx + 27, cy - 7, 70, name, 11, 700, 1.6, align='left'))
    return '\n'.join(s)

BTN = 'font-size: {fs}px; font-weight: 700; letter-spacing: {ls}px; cursor: pointer'
def pill(left, top, w, h, label, on, fs=13, ls=2):
    bg, fg = (WHITE, SALDK) if on else (SAL, WHITE)
    return (f'<button type="button" aria-pressed="{"true" if on else "false"}" style="position: absolute; left: {left:.0f}px; top: {top:.0f}px; width: {w}px; '
            f'height: {h}px; box-sizing: border-box; border: 3px solid {WHITE}; border-radius: {h // 2}px; background: {bg}; color: {fg}; padding: 0; '
            + BTN.format(fs=fs, ls=ls) + f'">{label}</button>')
def roundbtn(cx, cy, d, label, on, aria=None, fs=13):
    bg, fg = (WHITE, SALDK) if on else (SAL, WHITE)
    a = f' aria-label="{aria}"' if aria else ''
    return (f'<button type="button" aria-pressed="{"true" if on else "false"}"{a} style="position: absolute; left: {cx - d / 2:.0f}px; top: {cy - d / 2:.0f}px; '
            f'width: {d}px; height: {d}px; box-sizing: border-box; border: 3px solid {WHITE}; border-radius: {d // 2}px; background: {bg}; color: {fg}; padding: 0; '
            + BTN.format(fs=fs, ls=1.2) + f'">{label}</button>')
def seg(left, top, w, h, cells, sel, fs=12, ls=1.4, radius=10, aria=None):
    a = f' role="group" aria-label="{aria}"' if aria else ''
    s = [f'<div{a} style="position: absolute; left: {left:.0f}px; top: {top:.0f}px; width: {w}px; height: {h}px; box-sizing: border-box; '
         f'border: 3px solid {WHITE}; border-radius: {radius}px; overflow: hidden; display: flex">']
    for i, c in enumerate(cells):
        on = i == sel
        bl = f'border-left: 3px solid {WHITE}; ' if i else ''
        s.append(f'<button type="button" aria-pressed="{"true" if on else "false"}" style="flex: 1 1 0; border: 0; {bl}background: {WHITE if on else "none"}; '
                 f'color: {SALDK if on else WHITE}; padding: 0; ' + BTN.format(fs=fs, ls=ls) + f'">{c}</button>')
    s.append('</div>')
    return '\n'.join(s)
def header(cx, s, y=490): return div(cx - 120, y, 240, s, 11, 700, 2.6, .75)

def vu(gr):
    def vang(db): return -43 + 93 * (10 ** (db / 20) - 0.1) / 1.3125
    c = 115; px, py = c, c + 66
    s = [svgopen(230, KX[2] - 115, KY - 115, f'Gain reduction meter reading {gr:g} dB').replace('width="230" height="230"', 'width="218" height="218"').replace(f'left: {KX[2] - 115}px; top: {KY - 115}px', f'left: {KX[2] - 109}px; top: {KY - 109}px'),
         f'<circle cx="{c}" cy="{c}" r="110" fill="{WHITE}"></circle>',
         f'<path d="{arc(px, py, 108.4, -43, vang(0))}" stroke="{YEL}" stroke-width="13" fill="none"></path>',
         f'<path d="{arc(px, py, 108.4, vang(0), 50)}" stroke="{SAL}" stroke-width="13" fill="none"></path>']
    for db, lab in [(-20, '20'), (-10, '10'), (-5, '5'), (0, '0'), (3, '+3')]:
        a = vang(db); x1, y1 = pt(px, py, 86, a); x2, y2 = pt(px, py, 95, a); tx, ty = pt(px, py, 70, a)
        s.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{INK}" stroke-opacity=".4" stroke-width="1.8"></line>'
                 f'<text x="{tx:.1f}" y="{ty + 4:.1f}" font-size="12" font-weight="600" fill-opacity="0.6">{lab}</text>')
    for db in (-7, -3, -2, -1, 1, 2):
        a = vang(db); x1, y1 = pt(px, py, 90.4, a); x2, y2 = pt(px, py, 95.4, a)
        s.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{INK}" stroke-opacity=".22" stroke-width="1.2"></line>')
    s.append(f'<text x="{c}" y="{c + 42}" font-size="12" font-weight="700" fill-opacity="0.55" letter-spacing="2.4">GAIN REDUCTION</text>')
    a = vang(-gr); x2, y2 = pt(px, py, 112, a); x1, y1 = pt(px, py, 13, a)
    s.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{INK}" stroke-opacity=".85" stroke-width="2.4"></line>'
             f'<circle cx="{px}" cy="{py}" r="9" fill="{SAL}"></circle><circle cx="{px}" cy="{py}" r="3.4" fill="{WHITE}"></circle></svg>')
    s.append(div(KX[2] - 100, KY + 122, 200, 'GR', 14, 700, 2.6))
    s.append(div(KX[2] - 100, KY + 142, 200, f'{gr:.1f} dB', 12, 600, 0, .72))
    return '\n'.join(s)

def shell(model, title, big, stereo, gr, lower):
    tabs = []
    for i, m in enumerate(FILES):
        on = m == model
        bl = f'; border-left: 3px solid {WHITE}' if i else ''
        cur = ' aria-current="page"' if on else ''
        st = f'color: {SALDK}; background: {WHITE}' if on else f'color: {WHITE}'
        tabs.append(f'<a href="{FILES[m]}"{cur} style="flex: 1 1 0; display: flex; align-items: center; justify-content: center; {st}{bl}">{m}</a>')
    small = 'height: 24px; border: 0; border-radius: 12px; background: #FFFFFF; color: #3A302C; font-size: 11px; font-weight: 700; letter-spacing: 1.6px; cursor: pointer'
    body = f'''
<div style="position: absolute; left: 0; top: 0; width: {W}px; height: 42px; background: {YEL}"></div>
<button type="button" aria-pressed="false" style="position: absolute; left: 18px; top: 9px; width: 78px; {small}">BYPASS</button>
<button type="button" aria-pressed="false" style="position: absolute; left: 104px; top: 9px; width: 68px; {small}">DELTA</button>
<button type="button" aria-pressed="false" style="position: absolute; left: 180px; top: 9px; width: 86px; {small}">EXT KEY</button>
<div style="position: absolute; left: 650px; top: 14px; font-size: 12px; font-weight: 700; letter-spacing: 1.6px">OS</div>
<button type="button" style="position: absolute; left: 680px; top: 9px; width: 56px; {small}">STD</button>
<div style="position: absolute; left: 752px; top: 9px; width: 230px; height: 24px; border-radius: 12px; background: {WHITE}; display: flex; align-items: center">
<button type="button" style="flex: 1 1 0; {small}; background: none; display: flex; align-items: center; gap: 10px; padding: 0 0 0 16px"><svg width="14" height="10" viewBox="0 0 14 10" aria-hidden="true"><path d="M1 1H13M1 5H13M1 9H13" stroke="{INK}" stroke-width="1.8" stroke-linecap="round"></path></svg>MENU</button>
<div style="width: 1px; height: 14px; background: {INK}; opacity: 0.3"></div>
<button type="button" style="width: 84px; {small}; background: none">SAVE</button>
</div>
<div style="position: absolute; left: 18px; top: 58px; width: 214px; height: 50px; box-sizing: border-box; border: 3px solid {WHITE}; border-radius: 12px; overflow: hidden; display: flex">
<button type="button" aria-pressed="true" style="flex: 1 1 0; border: 0; background: {WHITE}; color: {SALDK}; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 1px; cursor: pointer"><span style="font-size: 10px; font-weight: 700; letter-spacing: 1.6px; opacity: 0.85">SLOT A</span><span style="font-size: 16px; font-weight: 700; letter-spacing: 1px">{model}</span></button>
<button type="button" aria-pressed="false" style="flex: 1 1 0; border: 0; border-left: 3px solid {WHITE}; background: {SAL}; color: {WHITE}; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 1px; cursor: pointer"><span style="font-size: 10px; font-weight: 700; letter-spacing: 1.6px">SLOT B</span><span style="font-size: 16px; font-weight: 700; letter-spacing: 1px">OFF</span></button>
</div>
<nav aria-label="Model" style="position: absolute; left: 250px; top: 58px; width: 732px; height: 50px; box-sizing: border-box; border: 3px solid {WHITE}; border-radius: 12px; overflow: hidden; display: flex; font-size: 16px; font-weight: 700; letter-spacing: 1.2px">
{chr(10).join(tabs)}
</nav>
{seg(KX[0] - 107, 136, 214, 32, stereo, 0, aria='Stereo')}
{rowknob(KX[1] - 62, 152, 1.0, 'MIX', 'MIX knob at 100 percent', 'left')}
{roundbtn(KX[1], 152, 42, 'AG', True, 'Auto gain')}
{rowknob(KX[1] + 62, 152, 0.0, 'HPF', 'Sidechain high-pass knob, off')}
{seg(KX[2] - 90, 136, 180, 32, ['GR', 'IN', 'OUT'], 0, aria='Meter')}
{big}
{knob(KX[1], KY, 'big', .5, 'OUTPUT', '0.0 dB', [(0, '−12'), (.5, '0'), (1, '+12')], bipolar=True)}
{vu(gr)}
{lower}
<img src="{PEG}" alt="Sound Aquarium Recording Pegasus logo" style="position: absolute; left: {KX[2] - 57.5:.1f}px; top: 508px; width: 115px; height: 118px">
<svg width="240" height="124" viewBox="0 0 240 124" style="position: absolute; left: {KX[2] - 120}px; top: 616px" role="img" aria-label="Sound Aquarium Recording, Complete Compressor" fill="{WHITE}">
<text x="45" y="40" font-family="DM Sans, sans-serif" font-weight="500" font-size="11.13" textLength="150" lengthAdjust="spacing">Sound Aquarium Recording</text>
<text x="45" y="60" font-family="DM Sans, sans-serif" font-weight="700" font-size="16.26" textLength="150" lengthAdjust="spacing">COMPLETE</text>
<text x="20" y="102" font-family="Yellowtail, cursive" font-size="49.3" textLength="200" lengthAdjust="spacingAndGlyphs">Compressor</text>
</svg>'''
    return f'''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>{title}</title>
<script src="./support.js"></script>
</head>
<body>
<x-dc>
<helmet>
<link rel="preconnect" href="https://fonts.googleapis.com">
<link href="https://fonts.googleapis.com/css2?family=DM+Sans:wght@500;600;700&amp;family=Yellowtail&amp;display=swap" rel="stylesheet">
<style>
body{{margin:0}}
a{{color:#3A302C;text-decoration:none}}a:hover{{color:#3A302C}}
button{{font-family:'DM Sans',sans-serif}}
</style>
</helmet>
<div style="width: {W}px; height: {H}px; position: relative; overflow: hidden; background: {SAL}; font-family: 'DM Sans', sans-serif; color: {INK}">
{body}
</div>
</x-dc>
<script type="text/x-dc" data-dc-script data-props='{{"$preview":{{"width":{W},"height":{H}}}}}'>
class Component extends DCLogic {{
renderVals() {{
return {{}};
}}
}}
</script>
</body>
</html>
'''

L, M = 180, 500            # lower-area columns: under INPUT and under OUTPUT
R1, R2 = 566, 688          # two rows of small knobs
R0 = 618                   # one row
RL = 626                   # one big knob
def build(model):
    ST = ['LINK', 'DUAL', 'M/S']
    if model == '33609':
        big = knob(KX[0], KY, 'big', .3, 'GAIN', '6 dB', [(0, '0'), (.5, '10'), (1, '20')], dots=11)
        lower = '\n'.join([header(L, 'COMPRESS'), header(M, 'LIMIT'),
            knob(110, R1, 'small', 0, 'THRESHOLD', '−20 dBu', [(0, '−20'), (1, '+10')], aria='Compressor threshold at -20 dBu'),
            knob(250, R1, 'small', .25, 'RATIO', '2:1', [(0, '1.5'), (1, '6')], dots=5),
            knob(110, R2, 'small', .8, 'RECOVERY', 'A1', [(0, '100'), (1, 'A2')], dots=6, aria='Compressor recovery at A1'),
            roundbtn(250, R2, 56, 'IN', True, 'Compressor in'), div(180, R2 + 50, 140, 'COMPRESSOR', 11, 700, 2),
            pill(M - 120, R1 - 20, 104, 40, 'FAST', False), pill(M + 8, R1 - 20, 120, 40, 'LIMITER', True),
            knob(430, R2, 'small', .727, 'THRESHOLD', '+12 dBu', [(0, '+4'), (1, '+15')], aria='Limiter threshold at +12 dBu'),
            knob(570, R2, 'small', .8, 'RECOVERY', 'A1', [(0, '50'), (1, 'A2')], dots=6, aria='Limiter recovery at A1')])
        return shell(model, 'Complete Compressor, 33609', big, ST, 11, lower)
    if model == '670':
        big = knob(KX[0], KY, 'big', 1.0, 'INPUT GAIN', '0 dB', [(0, '−20'), (.5, '−10'), (1, '0')], dots=11)
        lower = '\n'.join([knob(L, RL, 'large', 1.0, 'THRESHOLD', '10.0', [(0, '0'), (.5, '5'), (1, '10')], dots=11),
                           knob(M, RL, 'large', .4, 'TIME CONSTANT', '3 · 0.4 ms / 2 s', [(0, '1'), (1, '6')], dots=6)])
        return shell(model, 'Complete Compressor, 670', big, ['LINK', 'DUAL', 'LAT/V'], 9, lower)
    if model == '1176':
        big = knob(KX[0], KY, 'big', .65, 'INPUT', '−24 dB', [(0, '∞'), (.25, '40'), (.5, '30'), (.75, '20'), (1, '0')])
        lower = '\n'.join([header(L, 'TIMING', 522), header(M, 'RATIO', 522),
                           knob(110, R0, 'mid2', .5, 'ATTACK', '3 · 540 µs', [(0, 'OFF'), (1, '7')], dots=8),
                           knob(250, R0, 'mid2', 1.0, 'RELEASE', '7 · 50 ms', [(0, '1'), (1, '7')], dots=7),
                           seg(M - 150, R0 - 25, 300, 50, ['4', '8', '12', '20', 'ALL'], 0, fs=17, ls=1, radius=12, aria='Ratio')])
        return shell(model, 'Complete Compressor, 1176', big, ST, 6, lower)
    if model in ('LA2A', 'LA3A'):
        big = knob(KX[0], KY, 'big', .4, 'GAIN', '40', [(0, '0'), (.5, '50'), (1, '100')], dots=11)
        if model == 'LA2A':
            extra = [div(M - 130, 638, 260, 'VOICE', 11, 700, 2.6, .75), seg(M - 130, 658, 260, 42, ['VINTAGE', 'REISSUE'], 0, fs=13, aria='Voice')]
        else:
            extra = [div(M - 130, 638, 260, 'REAR GAIN SWITCH', 11, 700, 2.6, .75), seg(M - 130, 658, 260, 42, ['30 dB', '50 dB'], 0, fs=13, aria='Rear gain switch')]
        lower = '\n'.join([knob(L, RL, 'large', .7, 'PEAK REDUCTION', '70', [(0, '0'), (.5, '50'), (1, '100')], dots=11),
                           div(M - 130, 546, 260, 'MODE', 11, 700, 2.6, .75), seg(M - 130, 566, 260, 42, ['COMPRESS', 'LIMIT'], 0, fs=13, aria='Mode')] + extra)
        return shell(model, f'Complete Compressor, {model}', big, ST, 5 if model == 'LA2A' else 3, lower)
    if model == 'TG':
        big = knob(KX[0], KY, 'big', .5, 'INPUT', '6 · 0 dB', [(0, '1'), (.5, '6'), (1, '11')], dots=11)
        lower = '\n'.join([header(L, 'TIMING', 522),
                           knob(110, R0, 'mid2', .6, 'ATTACK', '4 · 4 ms', [(0, '1'), (1, '11')], dots=11),
                           knob(250, R0, 'mid2', .45, 'RELEASE', '10 · 250 ms', [(0, '1'), (1, '21')], dots=21),
                           div(M - 150, 534, 300, 'MODE', 11, 700, 2.6, .75), seg(M - 150, 554, 300, 42, ['COMP 1', 'COMP 2', 'LIMIT'], 2, fs=13, aria='Mode'),
                           div(M - 150, 632, 140, 'DRIVE', 11, 700, 2.6, .75), pill(M - 150, 652, 140, 42, 'THD', False),
                           div(M + 10, 632, 140, 'INPUT GAIN', 11, 700, 2.6, .75), seg(M + 10, 652, 140, 42, ['LOW', 'HIGH'], 0, fs=13, aria='Input gain')])
        return shell(model, 'Complete Compressor, TG', big, ST, 12, lower)
    if model == 'CLEAN':
        big = knob(KX[0], KY, 'big', .5, 'INPUT', '0 dB', [(0, '−12'), (.5, '0'), (1, '+12')], bipolar=True)
        lower = '\n'.join([header(L, 'DYNAMICS'), header(M, 'SHAPE'),
            knob(110, R1, 'small', .45, 'THRESHOLD', '−18 dBFS', [(0, '−60'), (1, '0')]),
            knob(250, R1, 'small', .3, 'RATIO', '4:1', [(0, '1'), (1, '∞')]),
            knob(110, R2, 'small', .3, 'ATTACK', '10 ms', [(0, '0.1'), (1, '100')]),
            knob(250, R2, 'small', .4, 'RELEASE', '200 ms', [(0, '10'), (1, '2 s')]),
            knob(430, R1, 'small', .5, 'KNEE', '6 dB', [(0, '0'), (1, '12')]),
            knob(570, R1, 'small', 0, 'LOOKAHEAD', 'OFF', [(0, '0'), (1, '5 ms')]),
            seg(M - 120, R2 - 21, 240, 42, ['PEAK', 'RMS'], 0, fs=13, aria='Detector')])
        return shell(model, 'Complete Compressor, CLEAN', big, ST, 4, lower)

if __name__ == '__main__':
    m = sys.argv[1]
    open(f'root/project/{FILES[m]}', 'w').write(build(m))
    print(FILES[m], len(build(m)))
