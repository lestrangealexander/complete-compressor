#!/usr/bin/env python3
"""Generates the Complete Compressor GUI mockup artboards (Design canvas .dc.html files)."""
import json, math, os, sys
from datetime import datetime, timezone

ROOT = sys.argv[1] if len(sys.argv) > 1 else '/home/claude/cc-gui/root'
PEGASUS = '/_blob/52b83a59f132aee8d9981a3907547a5a'
SAL, SALDK, YEL, INK, WHITE = '#FEA993', '#EE917B', '#FDE6B0', '#3A302C', '#FFFFFF'
FONT = "'DM Sans'"

def pt(cx, cy, R, a):
    r = math.radians(a)
    return cx + R * math.sin(r), cy - R * math.cos(r)

def arc(cx, cy, R, a0, a1):
    if a1 < a0:
        a0, a1 = a1, a0
    x0, y0 = pt(cx, cy, R, a0)
    x1, y1 = pt(cx, cy, R, a1)
    large = 1 if (a1 - a0) > 180 else 0
    return f'M{x0:.2f},{y0:.2f} A{R},{R} 0 {large} 1 {x1:.2f},{y1:.2f}'

def txt(x, y, s, size=13, weight=700, ls=0, fill=INK, op=1, anchor='middle', family=FONT):
    o = f' fill-opacity="{op}"' if op != 1 else ''
    return (f'<text x="{x:.2f}" y="{y:.2f}" font-family="{family}" font-size="{size}" font-weight="{weight}" '
            f'text-anchor="{anchor}" letter-spacing="{ls}" fill="{fill}"{o}>{s}</text>')

def knob(cx, cy, r, frac, label, readout, labels=(), steps=0, bipolar=False, kind='big'):
    """kind: big (r 46), mid (r 36), small (r 30)."""
    big = kind == 'big'
    tw = 6 if big else 5
    tr = r + (7 if big else 6)
    lr = r + (24 if big else 21)
    va = -135 + 270 * frac
    s = [f'<path d="{arc(cx, cy, tr, -135, 135)}" fill="none" stroke="{SALDK}" stroke-width="{tw}" stroke-linecap="round"/>']
    a0 = 0 if bipolar else -135
    if abs(va - a0) > 0.5:
        s.append(f'<path d="{arc(cx, cy, tr, a0, va)}" fill="none" stroke="{WHITE}" stroke-width="{tw}" stroke-linecap="round"/>')
    elif bipolar:
        x, y = pt(cx, cy, tr, 0)
        s.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="3" fill="{WHITE}"/>')
    if steps:
        dr = tr + (8 if big else 7)
        for i in range(steps):
            x, y = pt(cx, cy, dr, -135 + 270 * i / (steps - 1))
            s.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="1.5" fill="{INK}" fill-opacity="0.45"/>')
    for f, t in labels:
        x, y = pt(cx, cy, lr + (7 if steps else 0), -135 + 270 * f)
        s.append(txt(x, y + 4, t, size=11 if big else 10, weight=600, op=0.75))
    s.append(f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="{WHITE}"/>')
    x1, y1 = pt(cx, cy, r * 0.40, va)
    x2, y2 = pt(cx, cy, r * 0.80, va)
    s.append(f'<line x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}" stroke="{INK}" stroke-width="{2.76 if big else 2.3}" stroke-linecap="round"/>')
    ly = cy + r + (34 if big else 30)
    s.append(txt(cx, ly, label, size=13 if big else 12, ls=2.6 if big else 2.2))
    if readout:
        s.append(txt(cx, ly + 17, readout, size=12, weight=600, op=0.72))
    return '\n'.join(s)

# ---------- shared bits of markup ----------
def sel_box(left, top, w, h, cells, header=None, vertical=False, header_size=32, cell_font=17, ls=1.5, aria=''):
    """Tape-select style box. cells: list of (label, key) ; key -> holes {{key_bg}}, {{key_fg}}, {{key_on}}, onClick {{key_pick}}, optional display {{key_disp}}."""
    d = 'column' if vertical else 'row'
    out = [f'<div role="group" aria-label="{aria}" style="position: absolute; left: {left}px; top: {top}px; width: {w}px; height: {h}px; pointer-events: auto; '
           f'box-sizing: border-box; border: 3px solid #FFFFFF; border-radius: 12.5px; background: {SAL}; overflow: hidden; display: flex; flex-direction: {d}">']
    if header:
        if vertical:
            out.append(f'<div style="flex: 0 0 {header_size}px; display: flex; align-items: center; justify-content: center; padding-left: 2.2px; '
                       f'border-bottom: 3px solid #FFFFFF; color: #FFFFFF; font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 12.5px; letter-spacing: 2.2px">{header}</div>')
        else:
            out.append(f'<div style="flex: 0 0 {header_size}px; display: flex; align-items: center; justify-content: center; padding-left: 2px; '
                       f'color: #FFFFFF; font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 12px; letter-spacing: 2px">{header}</div>')
    for i, (lab, key, *rest) in enumerate(cells):
        sep = ''
        if vertical and i > 0:
            sep = 'border-top: 3px solid #FFFFFF; '
        if not vertical and (i > 0 or header):
            sep = 'border-left: 3px solid #FFFFFF; '
        disp = f'display: {{{{{key}_disp}}}}; ' if rest and rest[0] == 'disp' else ''
        out.append(f'<button type="button" onClick="{{{{{key}_pick}}}}" aria-pressed="{{{{{key}_on}}}}" style="{disp}flex: 1 1 0; min-width: 0; margin: 0; padding: 0 0 0 {ls}px; '
                   f'border: 0; {sep}font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: {cell_font}px; letter-spacing: {ls}px; cursor: pointer; '
                   f'background: {{{{{key}_bg}}}}; color: {{{{{key}_fg}}}}">{lab}</button>')
    out.append('</div>')
    return '\n'.join(out)

PANEL = (18, 124, 722, 350)  # x, y, w, h of the model panel

def panel_wrap(key, svg_body, html_body, aria):
    x, y, w, h = PANEL
    return (f'<div style="position: absolute; left: {x}px; top: {y}px; width: {w}px; height: {h}px; pointer-events: none; display: {{{{show_{key}}}}}">\n'
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="{x} {y} {w} {h}" role="img" aria-label="{aria}" '
            f'style="position: absolute; left: 0; top: 0">\n{svg_body}\n</svg>\n{html_body}\n</div>')

def local(left, top):
    return left - PANEL[0], top - PANEL[1]

def pill(left, top, w, h, label, key, size=13, ls=2):
    return (f'<button type="button" onClick="{{{{{key}_pick}}}}" aria-pressed="{{{{{key}_on}}}}" style="position: absolute; left: {left}px; top: {top}px; '
            f'width: {w}px; height: {h}px; margin: 0; padding: 0 0 0 {ls}px; box-sizing: border-box; border: 3px solid #FFFFFF; border-radius: {h / 2}px; pointer-events: auto; '
            f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: {size}px; letter-spacing: {ls}px; cursor: pointer; '
            f'background: {{{{{key}_bg}}}}; color: {{{{{key}_fg}}}}">{label}</button>')

def note(left, top, w, s, size=11, color=INK, op=0.75, ls=1.6, weight=700, align='center'):
    return (f'<div style="position: absolute; left: {left}px; top: {top}px; width: {w}px; text-align: {align}; font-family: \'DM Sans\', sans-serif; '
            f'font-weight: {weight}; font-size: {size}px; letter-spacing: {ls}px; color: {color}; opacity: {op}">{s}</div>')

# ---------- model panels ----------
def p1176():
    svg = '\n'.join([
        knob(115, 290, 46, 0.62, 'INPUT', '−24 dB', steps=0,
             labels=[(0, '∞'), (0.25, '40'), (0.5, '30'), (0.75, '20'), (1, '0')]),
        knob(440, 232, 30, 0.42, 'ATTACK', '3 · 0.4 ms', kind='small',
             labels=[(0, 'OFF')] + [(0.12 + 0.88 * i / 6, str(i + 1)) for i in range(7)]),
        knob(440, 378, 30, 1.0, 'RELEASE', '7 · 50 ms', kind='small',
             labels=[(0.12 + 0.88 * i / 6, str(i + 1)) for i in range(7)]),
        knob(610, 290, 46, 0.5, 'OUTPUT', '−18 dB',
             labels=[(0, '∞'), (0.25, '40'), (0.5, '30'), (0.75, '20'), (1, '0')]),
    ])
    l, t = local(222, 178)
    html = sel_box(l, t, 118, 282, [('20', 'r20'), ('12', 'r12'), ('8', 'r8'), ('4', 'r4'), ('ALL', 'rall')],
                   header='RATIO', vertical=True, cell_font=18, ls=2, aria='Ratio')
    return panel_wrap('m1176', svg, html, '1176 controls: input, attack, release and output knobs')

def pla(key, mode_prefix, info):
    svg = '\n'.join([
        knob(150, 302, 46, 0.45, 'PEAK REDUCTION', '45', labels=[(i / 5, str(i * 20)) for i in range(6)]),
        knob(590, 302, 46, 0.40, 'GAIN', '40', labels=[(i / 5, str(i * 20)) for i in range(6)]),
    ])
    l, t = local(302, 218)
    html = sel_box(l, t, 136, 150, [('COMPRESS', f'{mode_prefix}c'), ('LIMIT', f'{mode_prefix}l')],
                   header='MODE', vertical=True, cell_font=15, ls=2, aria='Compress or limit')
    nl, nt = local(282, 384)
    html += '\n' + note(nl, nt, 176, info)
    return panel_wrap(key, svg, html, f'{key.upper()} controls: peak reduction and gain knobs')

def p670():
    svg = '\n'.join([
        knob(130, 302, 46, 0.55, 'INPUT', '−4 dB', steps=11,
             labels=[(0, '−20'), (0.5, '−10'), (1, '0')]),
        knob(360, 302, 46, 0.65, 'THRESHOLD', '6.5', labels=[(i / 5, str(i * 2)) for i in range(6)]),
        knob(590, 302, 46, 0.4, 'TIME CONSTANT', '3 · 0.4 ms / 2 s', steps=6,
             labels=[(i / 5, str(i + 1)) for i in range(6)]),
    ])
    return panel_wrap('m670', svg, '', '670 controls: input, threshold and time constant knobs')

def ptg():
    svg = '\n'.join([
        knob(105, 290, 46, 0.65, 'INPUT', 'STEP 14', steps=21, labels=[(0, '1'), (0.5, '11'), (1, '21')]),
        knob(412, 232, 30, 0.3, 'ATTACK', 'POS 4', steps=11, kind='small', labels=[(0, '1'), (0.5, '6'), (1, '11')]),
        knob(412, 378, 30, 0.4, 'RELEASE', 'POS 9', steps=21, kind='small', labels=[(0, '1'), (0.5, '11'), (1, '21')]),
        knob(652, 290, 46, 0.6, 'OUTPUT', '+2 dB', bipolar=True, steps=21,
             labels=[(0, '−10'), (0.5, '0'), (1, '+10')]),
    ])
    l, t = local(192, 178)
    html = sel_box(l, t, 124, 172, [('COMP 1', 'tgc1'), ('COMP 2', 'tgc2'), ('LIMIT', 'tgl')],
                   header='MODE', vertical=True, cell_font=15, ls=2, aria='Compression mode')
    nl, nt = local(192, 362)
    html += '\n' + note(nl, nt, 124, 'DRIVE', color=WHITE, op=1, ls=2.2)
    l, t = local(192, 380)
    html += '\n' + sel_box(l, t, 124, 40, [('SOFT', 'tgs'), ('HARD', 'tgh')], cell_font=13, ls=1.6, aria='Input drive')
    l, t = local(490, 288)
    html += '\n' + pill(l, t, 82, 34, 'THD', 'thd')
    return panel_wrap('tg', svg, html, 'TG controls: input, attack, release and output knobs')

def pempty():
    x, y, w, h = PANEL
    html = (note(0, 150, w, 'SLOT B IS EMPTY', size=18, color=WHITE, op=1, ls=3)
            + '\n' + note(0, 182, w, 'Pick a model to run after slot A', size=14, color=WHITE, op=1, ls=0.4, weight=500))
    return panel_wrap('off', '', html, 'Slot B is empty')

# ---------- VU meter ----------
VCX, VCY = 862, 262
PIV = (VCX, VCY + 66)
def vu_ang(db):
    return -43 + 93 * (10 ** (db / 20) - 0.1) / 1.3125

def vu_face():
    s = [f'<circle cx="{VCX}" cy="{VCY}" r="110" fill="{WHITE}"/>']
    px, py = PIV
    s.append(f'<path d="{arc(px, py, 108.4, -43, vu_ang(0))}" fill="none" stroke="{YEL}" stroke-width="13" stroke-linecap="round"/>')
    s.append(f'<path d="{arc(px, py, 108.4, vu_ang(0), 50)}" fill="none" stroke="{SAL}" stroke-width="13" stroke-linecap="round"/>')
    for db, lab in [(-20, '20'), (-10, '10'), (-5, '5'), (0, '0'), (3, '+3')]:
        a = vu_ang(db)
        x1, y1 = pt(px, py, 86, a); x2, y2 = pt(px, py, 95, a)
        s.append(f'<line x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}" stroke="{INK}" stroke-opacity="0.4" stroke-width="1.8" stroke-linecap="round"/>')
        tx, ty = pt(px, py, 70, a)
        s.append(txt(tx, ty + 4, lab, size=12, weight=600, op=0.6))
    for db in (-7, -3, -2, -1, 1, 2):
        a = vu_ang(db)
        x1, y1 = pt(px, py, 90.4, a); x2, y2 = pt(px, py, 95.4, a)
        s.append(f'<line x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}" stroke="{INK}" stroke-opacity="0.22" stroke-width="1.2" stroke-linecap="round"/>')
    return '\n'.join(s)

def vu_dynamic():
    px, py = PIV
    return '\n'.join([
        f'<text x="{VCX}" y="{VCY + 42}" font-family="{FONT}" font-size="12" font-weight="700" text-anchor="middle" letter-spacing="2.4" fill="{INK}" fill-opacity="0.55">{{{{meterLabel}}}}</text>',
        f'<line x1="{px}" y1="{py - 13}" x2="{px}" y2="{py - 112}" stroke="{SALDK}" stroke-width="2.4" stroke-linecap="round" style="display: {{{{needle2}}}}; transform: rotate({{{{n2deg}}}}deg); transform-origin: {px}px {py}px"/>',
        f'<line x1="{px}" y1="{py - 13}" x2="{px}" y2="{py - 112}" stroke="{INK}" stroke-opacity="0.85" stroke-width="2.4" stroke-linecap="round" style="transform: rotate({{{{n1deg}}}}deg); transform-origin: {px}px {py}px"/>',
        f'<circle cx="{px}" cy="{py}" r="9" fill="{SAL}"/><circle cx="{px}" cy="{py}" r="3.4" fill="{WHITE}"/>',
    ])

# ---------- the whole faceplate ----------
def main_file():
    top = [
        f'<rect x="0" y="0" width="1000" height="42" fill="{YEL}"/>',
        txt(662, 26, 'OS', size=13, weight=600, ls=1.6),
        f'<rect x="752" y="9" width="230" height="24" rx="12" fill="{WHITE}"/>',
        f'<line x1="900" y1="14" x2="900" y2="28" stroke="{INK}" stroke-opacity="0.3" stroke-width="1.5" stroke-linecap="round"/>',
        vu_face(),
        # bottom: shared knobs
        knob(418, 548, 30, 0.0, 'SC HPF', 'OFF', kind='small', labels=[(0, 'OFF'), (0.5, '100'), (1, '500')]),
        knob(722, 548, 36, 1.0, 'MIX', '100 %', kind='mid', labels=[(0, '0'), (0.5, '50'), (1, '100')]),
        knob(916, 548, 36, 0.5, 'OUTPUT', '0.0 dB', kind='mid', bipolar=True, labels=[(0, '−12'), (0.5, '0'), (1, '+12')]),
        # brand block
        f'<rect x="23.5" y="501.5" width="117" height="117" rx="11" fill="{SAL}" stroke="{WHITE}" stroke-width="3"/>',
        txt(158, 532, 'Sound Aquarium Recording', size=11, weight=500, fill=WHITE, anchor='start'),
        txt(158, 556, 'COMPLETE', size=17, weight=700, ls=3.2, fill=WHITE, anchor='start'),
        txt(154, 600, 'Compressor', size=42, weight=400, fill=WHITE, anchor='start', family="'Yellowtail', cursive"),
    ]
    svg_static = (f'<svg xmlns="http://www.w3.org/2000/svg" width="1000" height="660" viewBox="0 0 1000 660" role="img" '
                  f'aria-label="Complete Compressor faceplate: top bar, VU meter, sidechain filter, mix and output knobs" '
                  f'style="position: absolute; left: 0; top: 0">\n' + '\n'.join(top) + '\n</svg>')
    svg_vu = (f'<svg xmlns="http://www.w3.org/2000/svg" width="1000" height="660" viewBox="0 0 1000 660" aria-hidden="true" '
              f'style="position: absolute; left: 0; top: 0; pointer-events: none">\n' + vu_dynamic() + '\n</svg>')

    tb = 'margin: 0; padding: 0; border: 0; font-family: \'DM Sans\', sans-serif; cursor: pointer'
    topbar = '\n'.join([
        f'<button type="button" onClick="{{{{byp_pick}}}}" aria-pressed="{{{{byp_on}}}}" style="position: absolute; left: 18px; top: 9px; width: 84px; height: 24px; {tb}; border-radius: 12px; font-weight: 600; font-size: 12px; letter-spacing: 1.4px; background: {{{{byp_bg}}}}; color: {{{{byp_fg}}}}">BYPASS</button>',
        f'<button type="button" onClick="{{{{dlt_pick}}}}" aria-pressed="{{{{dlt_on}}}}" style="position: absolute; left: 110px; top: 9px; width: 74px; height: 24px; {tb}; border-radius: 12px; font-weight: 600; font-size: 12px; letter-spacing: 1.4px; background: {{{{dlt_bg}}}}; color: {{{{dlt_fg}}}}">DELTA</button>',
        f'<button type="button" onClick="{{{{os_pick}}}}" aria-label="Quality: {{{{osText}}}}" style="position: absolute; left: 680px; top: 9px; width: 56px; height: 24px; {tb}; border-radius: 12px; font-weight: 700; font-size: 12px; letter-spacing: 0.8px; background: #FFFFFF; color: #3A302C">{{{{osText}}}}</button>',
        f'<button type="button" aria-label="Preset menu" style="position: absolute; left: 752px; top: 9px; width: 148px; height: 24px; {tb}; border-radius: 12px 0 0 12px; background: transparent; text-align: left">'
        f'<svg width="14" height="12" viewBox="0 0 14 12" aria-hidden="true" style="position: absolute; left: 15px; top: 6px"><path d="M1,1 H13 M1,6 H13 M1,11 H13" stroke="#3A302C" stroke-width="2" stroke-linecap="round" fill="none"/></svg>'
        f'<span style="position: absolute; left: 40px; top: 5px; font-weight: 600; font-size: 12px; letter-spacing: 1.6px; color: #3A302C">MENU</span></button>',
        f'<button type="button" aria-label="Save preset" style="position: absolute; left: 900px; top: 9px; width: 82px; height: 24px; {tb}; border-radius: 0 12px 12px 0; background: transparent; font-weight: 600; font-size: 12px; letter-spacing: 1.6px; color: #3A302C">SAVE</button>',
    ])

    # slot box (two two-line cells)
    def slot_cell(key, small, hole, first):
        sep = '' if first else 'border-left: 3px solid #FFFFFF; '
        return (f'<button type="button" onClick="{{{{{key}_pick}}}}" aria-pressed="{{{{{key}_on}}}}" style="flex: 1 1 0; min-width: 0; margin: 0; padding: 0; border: 0; {sep}'
                f'display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 1px; cursor: pointer; font-family: \'DM Sans\', sans-serif; '
                f'background: {{{{{key}_bg}}}}; color: {{{{{key}_fg}}}}">'
                f'<span style="font-weight: 700; font-size: 10px; letter-spacing: 1.8px; color: {{{{{key}_sub}}}}">{small}</span>'
                f'<span style="font-weight: 700; font-size: 17px; letter-spacing: 1.5px">{{{{{hole}}}}}</span></button>')
    slots = (f'<div role="group" aria-label="Slots: A runs first, then B" style="position: absolute; left: 18px; top: 58px; width: 214px; height: 52px; box-sizing: border-box; '
             f'border: 3px solid #FFFFFF; border-radius: 12.5px; background: {SAL}; overflow: hidden; display: flex">'
             + slot_cell('sA', 'SLOT A', 'slotAName', True) + slot_cell('sB', 'SLOT B', 'slotBName', False) + '</div>')
    models = sel_box(248, 58, 492, 52, [('1176', 'p1176'), ('LA2A', 'pla2a'), ('LA3A', 'pla3a'), ('670', 'p670'), ('TG', 'ptg'), ('OFF', 'poff', 'disp')],
                     header='MODEL', header_size=78, cell_font=17, ls=1.5, aria='Model in the selected slot')
    meter_sel = sel_box(772, 62, 180, 44, [('GR', 'mgr'), ('IN', 'min'), ('OUT', 'mout')], cell_font=14, ls=1.8, aria='Meter shows')

    # panel frame with header
    x, y, w, h = PANEL
    frame = (f'<div style="position: absolute; left: {x}px; top: {y}px; width: {w}px; height: {h}px; box-sizing: border-box; border: 3px solid #FFFFFF; border-radius: 14px">'
             f'<div style="height: 40px; box-sizing: border-box; border-bottom: 3px solid #FFFFFF; display: flex; align-items: center; gap: 14px; padding: 0 10px 0 16px; '
             f'font-family: \'DM Sans\', sans-serif; color: #FFFFFF">'
             f'<span style="font-weight: 700; font-size: 21px; letter-spacing: 2.2px">{{{{modelName}}}}</span>'
             f'<span style="font-weight: 600; font-size: 11.5px; letter-spacing: 1.6px; flex: 1 1 auto; min-width: 0; white-space: nowrap; overflow: hidden">{{{{modelDesc}}}}</span>'
             f'<span style="display: {{{{linkedDisp}}}}; font-weight: 700; font-size: 11.5px; letter-spacing: 1.8px">STEREO LINKED</span>'
             f'<span role="group" aria-label="Channel shown" style="display: {{{{chanDisp}}}}; gap: 6px">'
             f'<button type="button" onClick="{{{{c1_pick}}}}" aria-pressed="{{{{c1_on}}}}" style="height: 24px; min-width: 62px; padding: 0 10px; margin: 0; box-sizing: border-box; border: 2px solid #FFFFFF; border-radius: 12px; '
             f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 11.5px; letter-spacing: 1.4px; cursor: pointer; background: {{{{c1_bg}}}}; color: {{{{c1_fg}}}}">{{{{chan1}}}}</button>'
             f'<button type="button" onClick="{{{{c2_pick}}}}" aria-pressed="{{{{c2_on}}}}" style="height: 24px; min-width: 62px; padding: 0 10px; margin: 0; box-sizing: border-box; border: 2px solid #FFFFFF; border-radius: 12px; '
             f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 11.5px; letter-spacing: 1.4px; cursor: pointer; background: {{{{c2_bg}}}}; color: {{{{c2_fg}}}}">{{{{chan2}}}}</button>'
             f'</span></div></div>')

    panels = '\n'.join([p1176(), pla('la2a', 'l2', 'VOICE · {{voiceText}}'), pla('la3a', 'l3', 'T4B OPTO CELL'), p670(), ptg(), pempty()])

    readout = note(782, 392, 140, '{{meterReadout}}', size=15, color=WHITE, op=1, ls=1.2)

    # bottom shared controls
    shared = '\n'.join([
        note(482, 492, 173, 'STEREO', color=WHITE, op=1, ls=2.2),
        sel_box(482, 510, 173, 42, [('LINK', 'stl'), ('DUAL', 'std'), ('{{msText}}', 'stm')], cell_font=13, ls=1.4, aria='Stereo mode'),
        pill(482, 566, 173, 36, 'EXT KEY', 'key', size=13, ls=2.2),
        f'<button type="button" onClick="{{{{ag_pick}}}}" aria-pressed="{{{{ag_on}}}}" aria-label="Auto gain" style="position: absolute; left: 791px; top: 520px; width: 56px; height: 56px; '
        f'margin: 0; padding: 0 0 0 1.2px; box-sizing: border-box; border: 3px solid #FFFFFF; border-radius: 50%; background: {{{{ag_bg}}}}; color: {{{{ag_fg}}}}; '
        f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 18px; letter-spacing: 1.2px; cursor: pointer">AG</button>',
    ])

    # ADV overlay
    def row(top, label, right, disp=None):
        d = f'display: {{{{{disp}}}}}; ' if disp else 'display: flex; '
        return (f'<div style="position: absolute; left: 14px; top: {top}px; width: 202px; height: 40px; {d}align-items: center; justify-content: space-between; '
                f'border-top: 1.5px solid #EFCB86; font-family: \'DM Sans\', sans-serif">'
                f'<span style="font-weight: 700; font-size: 10.5px; letter-spacing: 1.5px; color: #3A302C">{label}</span>{right}</div>')
    def chip(s, bg=YEL, fg=INK):
        return (f'<span style="display: inline-flex; align-items: center; height: 22px; padding: 0 9px; border-radius: 11px; background: {bg}; color: {fg}; '
                f'font-weight: 700; font-size: 11px; letter-spacing: 0.8px; white-space: nowrap">{s}</span>')
    def mini(label, key):
        return (f'<button type="button" onClick="{{{{{key}_pick}}}}" aria-pressed="{{{{{key}_on}}}}" style="height: 22px; padding: 0 8px; margin: 0; border: 0; border-radius: 11px; '
                f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 10px; letter-spacing: 0.9px; cursor: pointer; background: {{{{{key}_bg}}}}; color: {{{{{key}_fg}}}}">{label}</button>')
    adv = (f'<div role="region" aria-label="Advanced settings" style="position: absolute; left: 752px; top: 116px; width: 230px; height: 270px; display: {{{{advDisp}}}}; '
           f'background: #FFFFFF; border-radius: 14px; box-shadow: 0 6px 18px rgba(58, 48, 44, 0.18)">'
           f'<div style="position: absolute; left: 16px; top: 13px; font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 12.5px; letter-spacing: 2.2px; color: #3A302C">ADVANCED</div>'
           f'<button type="button" aria-label="Reset the advanced settings" style="position: absolute; right: 10px; top: 8px; width: 28px; height: 28px; margin: 0; padding: 0; border: 0; border-radius: 14px; background: #FDE6B0; cursor: pointer">'
           f'<svg width="14" height="14" viewBox="0 0 14 14" aria-hidden="true" style="position: absolute; left: 7px; top: 7px"><path d="M2.5,7 A4.5,4.5 0 1 0 4,3.6 M2.2,1.6 L2.4,4.4 L5.2,4.1" fill="none" stroke="#3A302C" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"/></svg></button>'
           + row(42, 'CALIBRATION', chip('0 VU = −18 dBFS'))
           + row(82, 'RENDER', chip('HQ'))
           + row(122, 'AG', '<span style="display: inline-flex; gap: 6px; align-items: center">' + chip('+4.2 dB HELD') + chip('RELEARN', bg=INK, fg=WHITE) + '</span>')
           + row(162, 'VOICE', '<span role="group" aria-label="LA2A voice" style="display: inline-flex; gap: 4px">' + mini('VINTAGE', 'vv') + mini('REISSUE', 'vr') + '</span>', disp='advLa2a')
           + row(202, 'HF EMPHASIS', chip('R37 · 50 %'), disp='advLa2a')
           + row(162, 'DC THRESHOLD', chip('0.0'), disp='adv670')
           + row(202, 'BIAS DRIFT', chip('OFF'), disp='adv670')
           + row(162, 'MODEL', '<span style="font-weight: 600; font-size: 10.5px; color: #3A302C; opacity: 0.75">No extra settings</span>', disp='advNone')
           + '</div>')
    advbtn = (f'<button type="button" onClick="{{{{adv_pick}}}}" aria-pressed="{{{{adv_on}}}}" aria-label="Advanced settings" style="position: absolute; left: 930px; top: 386px; width: 46px; height: 46px; '
              f'margin: 0; padding: 0 0 0 1px; box-sizing: border-box; border: 3px solid #FFFFFF; border-radius: 50%; background: {{{{adv_bg}}}}; color: {{{{adv_fg}}}}; '
              f'font-family: \'DM Sans\', sans-serif; font-weight: 700; font-size: 12px; letter-spacing: 1px; cursor: pointer">ADV</button>')

    body = '\n'.join([svg_static, topbar, slots, models, meter_sel, frame, panels, svg_vu, readout,
                      f'<img src="{PEGASUS}" alt="Sound Aquarium Pegasus badge" style="position: absolute; left: 36px; top: 512px; width: 92px; height: 94px">',
                      shared, adv, advbtn])

    props = {
        'model': {'editor': 'enum', 'options': ['1176', 'la2a', 'la3a', '670', 'tg'], 'default': '1176'},
        'slotB': {'editor': 'enum', 'options': ['off', '1176', 'la2a', 'la3a', '670', 'tg'], 'default': 'off'},
        'slot': {'editor': 'enum', 'options': ['A', 'B'], 'default': 'A'},
        'stereo': {'editor': 'enum', 'options': ['link', 'dual', 'ms'], 'default': 'link'},
        'adv': {'editor': 'boolean', 'default': False},
        '$preview': {'width': 1000, 'height': 660},
    }
    js = r'''
class Component extends DCLogic {
renderVals() {
const st = this.state || {};
const p = this.props || {};
const slot = st.slot || p.slot || 'A';
const mA = st.mA || p.model || '1176';
const mB = st.mB || p.slotB || 'off';
const m = slot === 'B' ? mB : mA;
const stereo = st.stereo || p.stereo || 'link';
const adv = st.adv !== undefined ? st.adv : (p.adv === true || p.adv === 'true');
const meter = st.meter || 'gr';
const NAME = { '1176': '1176', la2a: 'LA2A', la3a: 'LA3A', '670': '670', tg: 'TG', off: 'OFF' };
const DESC = { '1176': 'FET LIMITING AMPLIFIER · BLACKFACE LN', la2a: 'OPTO LEVELING AMPLIFIER · TUBE', la3a: 'OPTO LEVELING AMPLIFIER · SOLID STATE',
  '670': 'VARIABLE-MU TUBE LIMITER', tg: 'ZENER LIMITER · TG12413', off: 'NOTHING CHAINED AFTER SLOT A' };
const KEY = { '1176': 'm1176', la2a: 'la2a', la3a: 'la3a', '670': 'm670', tg: 'tg', off: 'off' };
const v = {};
Object.keys(KEY).forEach((id) => { v['show_' + KEY[id]] = m === id ? 'block' : 'none'; });
v.modelName = slot === 'B' && m === 'off' ? 'SLOT B' : NAME[m];
v.modelDesc = DESC[m];
v.slotAName = NAME[mA];
v.slotBName = NAME[mB];
const on = (k, isOn, pick) => { v[k + '_bg'] = isOn ? '#FFFFFF' : '#FEA993'; v[k + '_fg'] = isOn ? '#FEA993' : '#FFFFFF'; v[k + '_on'] = isOn ? 'true' : 'false'; v[k + '_pick'] = pick; };
const dark = (k, isOn, pick) => { v[k + '_bg'] = isOn ? '#3A302C' : '#FFFFFF'; v[k + '_fg'] = isOn ? '#FFFFFF' : '#3A302C'; v[k + '_on'] = isOn ? 'true' : 'false'; v[k + '_pick'] = pick; };
const set = (o) => () => this.setState(o);
on('sA', slot === 'A', set({ slot: 'A' }));
on('sB', slot === 'B', set({ slot: 'B' }));
v.sA_sub = slot === 'A' ? 'rgba(58, 48, 44, 0.7)' : '#FFFFFF';
v.sB_sub = slot === 'B' ? 'rgba(58, 48, 44, 0.7)' : '#FFFFFF';
['1176', 'la2a', 'la3a', '670', 'tg', 'off'].forEach((id) => {
  const key = 'p' + (id === 'off' ? 'off' : id);
  on(key, m === id, set(slot === 'B' ? { mB: id } : { mA: id }));
});
v.poff_disp = slot === 'B' ? 'block' : 'none';
const ratio = st.ratio || '4';
['20', '12', '8', '4', 'all'].forEach((r) => on('r' + r, ratio === r, set({ ratio: r })));
const l2 = st.l2 || 'c'; on('l2c', l2 === 'c', set({ l2: 'c' })); on('l2l', l2 === 'l', set({ l2: 'l' }));
const l3 = st.l3 || 'c'; on('l3c', l3 === 'c', set({ l3: 'c' })); on('l3l', l3 === 'l', set({ l3: 'l' }));
const tgm = st.tgm || 'c2'; on('tgc1', tgm === 'c1', set({ tgm: 'c1' })); on('tgc2', tgm === 'c2', set({ tgm: 'c2' })); on('tgl', tgm === 'l', set({ tgm: 'l' }));
const drv = st.drv || 's'; on('tgs', drv === 's', set({ drv: 's' })); on('tgh', drv === 'h', set({ drv: 'h' }));
const thd = st.thd === true; on('thd', thd, set({ thd: !thd }));
on('stl', stereo === 'link', set({ stereo: 'link' })); on('std', stereo === 'dual', set({ stereo: 'dual' })); on('stm', stereo === 'ms', set({ stereo: 'ms' }));
v.msText = m === '670' ? 'LAT/V' : 'M/S';
const chan = st.chan || 1;
on('c1', chan === 1, set({ chan: 1 })); on('c2', chan === 2, set({ chan: 2 }));
v.chan1 = stereo === 'ms' ? (m === '670' ? 'LAT' : 'MID') : 'CH 1';
v.chan2 = stereo === 'ms' ? (m === '670' ? 'VERT' : 'SIDE') : 'CH 2';
const showChan = stereo !== 'link' && m !== 'off';
v.chanDisp = showChan ? 'inline-flex' : 'none';
v.linkedDisp = stereo === 'link' && m !== 'off' ? 'inline' : 'none';
const key = st.key === true; on('key', key, set({ key: !key }));
const ag = st.ag !== undefined ? st.ag : true; on('ag', ag, set({ ag: !ag }));
on('adv', adv, set({ adv: !adv }));
v.advDisp = adv ? 'block' : 'none';
v.advLa2a = m === 'la2a' ? 'flex' : 'none';
v.adv670 = m === '670' ? 'flex' : 'none';
v.advNone = m !== 'la2a' && m !== '670' ? 'flex' : 'none';
const voice = st.voice || 'vintage';
dark('vv', voice === 'vintage', set({ voice: 'vintage' })); dark('vr', voice === 'reissue', set({ voice: 'reissue' }));
v.vv_bg = voice === 'vintage' ? '#3A302C' : '#FDE6B0'; v.vr_bg = voice === 'reissue' ? '#3A302C' : '#FDE6B0';
v.voiceText = voice === 'vintage' ? 'VINTAGE' : 'REISSUE';
const byp = st.byp === true; dark('byp', byp, set({ byp: !byp }));
const dlt = st.dlt === true; dark('dlt', dlt, set({ dlt: !dlt }));
const OS = ['ECO', 'STD', 'HQ']; const osI = st.osI !== undefined ? st.osI : 1;
v.osText = OS[osI]; v.os_pick = set({ osI: (osI + 1) % 3 });
on('mgr', meter === 'gr', set({ meter: 'gr' })); on('min', meter === 'in', set({ meter: 'in' })); on('mout', meter === 'out', set({ meter: 'out' }));
const LBL = { gr: 'GAIN REDUCTION', in: 'INPUT VU', out: 'OUTPUT VU' };
const DB1 = { gr: -6, in: 0, out: -1 }; const DB2 = { gr: -3.5, in: -4, out: -3 };
const RD = { gr: '6.0 dB GR', in: '0.0 VU', out: '−1.0 VU' };
v.meterLabel = LBL[meter]; v.meterReadout = m === 'off' ? '—' : RD[meter];
const ang = (db) => -43 + 93 * (Math.pow(10, db / 20) - 0.1) / 1.3125;
const needle = (db, k) => { v[k + 'deg'] = ang(db).toFixed(2); };
needle(m === 'off' ? -20 : DB1[meter], 'n1'); needle(DB2[meter], 'n2');
v.needle2 = showChan ? 'inline' : 'none';
return v;
}
}
'''
    return page('Complete Compressor — faceplate', body, props, js)

def page(title, body, props, js):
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
<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=DM+Sans:ital,opsz,wght@0,9..40,100..1000;1,9..40,100..1000&amp;family=Yellowtail&amp;display=swap">
<style>
body{{margin:0}}
</style>
</helmet>
<div style="position: relative; width: 1000px; height: 660px; overflow: hidden; background: #FEA993; color: #3A302C; font-family: 'DM Sans', sans-serif">
{body}
</div>
</x-dc>
<script type="text/x-dc" data-dc-script data-props='{json.dumps(props, ensure_ascii=False)}'>{js}</script>
</body>
</html>
'''

def importer(title, attrs):
    body = f'<dc-import name="Main" {attrs} hint-size="1000px,660px"></dc-import>'
    js = '\nclass Component extends DCLogic {\nrenderVals() {\nreturn {};\n}\n}\n'
    return page(title, body, {'$preview': {'width': 1000, 'height': 660}}, js)

BOARDS = [
    ('Main.dc.html', 'Interactive: 1176 in slot A (click MODEL, SLOT, the ratio buttons, ADV, AG)', None),
    ('LA2A.dc.html', 'LA2A with the ADVANCED panel open (vintage or reissue voice)', ('LA2A with the advanced panel open', 'model="la2a" adv="{{ true }}"')),
    ('LA3A.dc.html', 'LA3A', ('LA3A', 'model="la3a"')),
    ('F670.dc.html', '670 in LAT/VERT (mid-side), showing the LAT channel', ('670 in lateral and vertical mode', 'model="670" stereo="ms"')),
    ('TG.dc.html', 'TG (Zener limiter)', ('TG Zener limiter', 'model="tg"')),
    ('Chain.dc.html', 'Chain: 1176 in slot A, then LA2A in slot B (slot B selected)', ('1176 into LA2A chain', 'slot="B" slot-b="la2a"')),
]

def canvas():
    boards, order = {}, []
    for i, (path, title, _) in enumerate(BOARDS):
        col, rowi = i % 2, i // 2
        boards[path] = {'x': col * 1080, 'y': rowi * 780, 'w': 1000, 'h': 660, 'title': title, 'is_interactive': True}
        order.append(path)
    return {
        'v': 3,
        'createdOnFiles': {'v': 1, 'at': datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')},
        'title': 'Complete Compressor GUI mockup',
        'launch': {'view': 'canvas'},
        'pages': [],
        'boards': boards,
        'order': order,
        'notes': {'title': {'x': 0, 'y': -300, 'text': 'Complete Compressor — faceplate v1 (UVP and Technical Tape style)', 'kind': 'title1', 'maxW': 2080}},
        'designSystems': [],
    }

if __name__ == '__main__':
    os.makedirs(os.path.join(ROOT, 'project'), exist_ok=True)
    with open(os.path.join(ROOT, 'project', 'canvas.json'), 'w') as f:
        json.dump(canvas(), f, indent=2, ensure_ascii=False)
    with open(os.path.join(ROOT, 'project', 'Main.dc.html'), 'w') as f:
        f.write(main_file())
    for path, _, imp in BOARDS[1:]:
        with open(os.path.join(ROOT, 'project', path), 'w') as f:
            f.write(importer(*imp))
    for path, *_ in BOARDS:
        print(path, os.path.getsize(os.path.join(ROOT, 'project', path)))
