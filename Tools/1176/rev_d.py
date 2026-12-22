#!/usr/bin/env python3
"""UREI 1176LN Rev D, as a SPICE netlist (ngspice), for studying the circuit and deriving the plug-in's model.

The main board follows the netlist of a board copied from UREI's Rev D schematic
(github.com/dwmclean1/2532-Dual-Compressor, main_board.sch; extracted to rev_d_main_board_netlist.txt), with
values cross-checked against the mnats Rev D bill of materials. Off-board parts (input pad and transformer,
ratio switch, attack/release/output pots, output transformer) are built here from the same sources; the output
transformer's winding ratios are not published and are set to meet UA's specifications (45 dB gain, +22 dBm at
under 0.5 % THD) - see design notes.

  python3 rev_d.py op                 # DC operating point
  (imported by the study scripts for transient runs)
"""
import os, subprocess, tempfile, numpy as np

MODELS = """
.model J2N5457 NJF(Beta=1.125m Betatce=-.5 Rd=1 Rs=1 Lambda=2.3m Vto=-1.372 Vtotc=-2.5m Is=181.3f Isr=1.747p N=1 Nr=2 Xti=3 Alpha=2.543u Vk=134.1 Cgd=2.16p M=.3622 Pb=1 Fc=.5 Cgs=2.73p)
.model Q2N3707 NPN(Is=20.3f Xti=3 Eg=1.11 Vaf=100 Bf=400 Ne=1.5 Ise=0 Ikf=0.2 Xtb=1.5 Br=4 Nc=2 Isc=0 Ikr=0 Rc=1 Cjc=6p Mjc=.3 Vjc=.75 Fc=.5 Cje=8p Mje=.33 Vje=.75 Tr=10n Tf=400p Itf=1 Vtf=2 Xtf=3 Rb=10)
.model Q2N3391 NPN(Is=14.34f Xti=3 Eg=1.11 Vaf=74.03 Bf=400 Ne=1.307 Ise=14.34f Ikf=.2847 Xtb=1.5 Br=6.092 Nc=2 Isc=0 Ikr=0 Rc=1 Cjc=7.306p Mjc=.3416 Vjc=.75 Fc=.5 Cje=22.01p Mje=.377 Vje=.75 Tr=46.91n Tf=411.1p Itf=.6 Vtf=1.7 Xtf=3 Rb=10)
.model Q2N3053 NPN(Is=40f Xti=3 Eg=1.11 Vaf=100 Bf=120 Ne=1.5 Ise=0 Ikf=.4 Xtb=1.5 Br=4 Nc=2 Isc=0 Ikr=0 Rc=0.5 Cjc=15p Mjc=.3 Vjc=.75 Fc=.5 Cje=60p Mje=.33 Vje=.75 Tr=50n Tf=500p Itf=1 Vtf=2 Xtf=3 Rb=5)
.model D1N914 D(Is=2.52n Rs=.568 N=1.752 Cjo=4p M=.4 tt=20n Iave=200m Vpk=75)
.model DFDH333 D(Is=10p Rs=2 N=1.9 Cjo=3p M=.4 tt=10n)
"""

# ratio switch positions: (AC tap, bias tap) on the ratio board's two ladders; 'all' shorts both ladders
RATIO_POS = {4: 1, 8: 2, 12: 3, 20: 4}
IN_GAIN = 0.237   # input transformer and pad: sets 45 dB through the unit with both knobs at 0 (UA spec)


def netlist(ratio=4, attack=0.5, release=0.5, qbias=0.5, out_pot=1.0, in_level=1.0, source='', analysis='',
            trim=0.5, load=600.0, extra=''):
    """ratio: 4, 8, 12, 20 or 'all'. attack/release: 0..1 of the pot (1 = fastest, as on the knob's 7).
    qbias: R59 wiper (0..1). out_pot: OUTPUT pot (0..1, audio taper applied). in_level: input attenuator gain
    (linear, 0..1). source: SPICE source line(s) driving node 'src' against ground."""
    ra = 25e3 * (1.0 - attack) + 1.0        # attack pot R55 (25k): knob 7 = 0 ohm
    rr = 5e6 * (1.0 - release) + 1.0        # release pot R56 (5M)
    # audio-taper output pot (250k): wiper fraction ~ 10 % at mid travel
    w = max(1e-6, out_pot ** 3.3 if out_pot < 1 else 1.0)
    rtop, rbot = 250e3 * (1 - w) + 1.0, 250e3 * w + 1.0
    t = 100.0 * trim + 0.5                   # R86 distortion trim (100R), as a variable resistor
    q = min(max(qbias, 1e-3), 1 - 1e-3)
    sw = ''
    if ratio == 'all':
        sw = 'Rsa1 a1 a2 1m\nRsa2 a2 a3 1m\nRsa3 a3 a4 1m\nRswa a1 p22 1m\nRsc1 c1 c2 1m\nRsc2 c2 c3 1m\nRsc3 c3 c4 1m\nRswc c1 p21 1m\n'
    else:
        k = RATIO_POS[ratio]
        sw = f'Rswa a{k} p22 1m\nRswc c{k} p21 1m\n'
    return f"""* UREI 1176LN Rev D
.options method=gear reltol=1e-4 abstol=1e-12 vntol=1e-7 itl1=500 itl4=200
VPOS pos 0 DC 30
VNEG neg 0 DC -10
* --- input: source -> input attenuator (gain in_level) -> input transformer (modelled ideal, 1:1 here) -> R4
{source}
Ein inx 0 src 0 {in_level * IN_GAIN}
Rin inx p_in 150
R4 p_in 0 270
* --- gain reduction stage: R5, FET (source bootstrapped by C28 to the preamp emitter divider)
R5 p_in n21 27k
J1 n21 n23 n24 J2N5457
R10 n24 0 10k
C28 n27 n24 100u
C1 n21 n22 1u
R8 n22 n29 1k
* gate network: R6/C3 from the distortion-trim tap (via C9), R7/C6 from C22
R6 n26 n23 2.2Meg
C3 n26 n23 200p
R7 p7 n23 2.2Meg
C6 p7 n23 200p
C9 n26 n32 0.22u
C22 p7 0 0.22u
* --- preamp (Q2, Q3, Q14) with LN feedback network
C2 n29 0 27p
R9 n29 n35 560k
Q2 n34 n29 n31 Q2N3391
R18 n31 n27 180
R84 n27 0 180
R85 n31 n33 150
Rtrim n32 n33 {t}
Q3 n15 n34 n38 Q2N3391
R13 n34 n36 1Meg
R14 n15 n36 22k
R17 n36 pos 6.8k
C4 n36 0 100u
R11 n38 n35 82
R12 n35 0 1.8k
C5 n35 0 100u
Q14 pos n15 n40 Q2N3391
R15 n40 n32 6.8k
C7 n40 p15 1u
* --- output pot (R23) and ratio ladder hang on p15
Rot p15 p17w {rtop}
Rob p17w 0 {rbot}
R78 p15 a4 56k
R19 a4 a3 68k
R20 a3 a2 56k
R21 a2 a1 56k
R22 a1 0 47k
{sw}
* --- line amp (Q4, Q5, Q6) and output transformer
C8 p17w n45 0.15u
R25 n45 0 2.7Meg
R24 n45 n47 2.7Meg
Q4 n47 n45 n19 Q2N3391
R27 n19 0 1.5k
R28 n19 grey 27k
R31 n19 n54 10k
C13 n54 whtred 270p
R26 n47 n53 68k
R34 n53 pos 8.2k
C12 n53 0 100u
C10 n47 n49 1u
C11 n49 brown 10p
R29 n49 brown 1.2Meg
R30 n49 n51 150k
D1 n51 0 D1N914
Q5 n53 n49 n37 Q2N3707
Q6 brown n37 q6e Q2N3053
C14 q6e 0 0.033u
R33 brown n58 560
C15 n58 grey 0.0047u
R32 whtred 0 39
* output transformer: collector winding (brown-pos), emitter winding (q6e-whtred), feedback winding (grey-0),
* secondary (out+ out-) into the load. Turns: collector 1, emitter 0.1, feedback 0.25, secondary 0.75
Lc brown pos 10
Le q6e whtred 0.1
Lf grey 0 0.625
Ls outp 0 5.625
K1 Lc Le 0.999
K2 Lc Lf 0.999
K3 Lc Ls 0.999
K4 Le Lf 0.999
K5 Le Ls 0.999
K6 Lf Ls 0.999
Rload outp 0 {load}
* --- sidechain amplifier (Q7..Q10)
C17 p22 n30 1u
R36 n30 n43 1Meg
R37 n30 0 470k
Q7 n43 n30 n46 Q2N3707
R38 n43 n52 47k
R39 n46 n48 4.7k
R41 n48 0 270
R40 n48 n55 2.4k
R46 n46 n64 47k
Q8 pos n43 n55 Q2N3707
C20 n55 n50 6.8u
R42 n55 n57 182k
R43 n57 n59 38.3k
Q9 n61 n57 n60 Q2N3707
R48 n60 n59 7.68k
R49 n59 n64 2.4k
R50 n59 0 180
R47 n61 n52 44.2k
Q10 pos n61 n64 Q2N3707
C19 n64 n67 6.8u
R51 n52 pos 4.7k
C18 n52 0 47u
* rectifier, biased from the ratio switch's bias ladder via R52/R53 (C21 decoupled)
R52 p21 n67 47k
R53 p21 n50 47k
C21 0 p21 100u
D2 n67 p19 DFDH333
D3 n50 p19 DFDH333
* attack (R54 + R55) into C22; release (R56 + R57) from C22 to the Q-bias wiper
R54 p19 pa 470
Ratk pa p7 {ra}
Rrel p7 pr {rr}
R57 pr p18 270k
* Q-bias network (R35, R60, R59) and the ratio bias ladder (R58, R61, R62, R63, R64)
R35 neg n41 10k
R60 n41 0 3.9k
R59a n41 p18 {2e3 * (1 - q)}
R59b p18 0 {2e3 * q}
R58 p18 c1 150
R61 c1 c2 470
R62 c2 c3 560
R63 c3 c4 1.5k
R64 c4 neg 1.5k
R45 p21 c1 10Meg
{MODELS}
{extra}
{analysis}
.end
"""


def run(text, timeout=1200):
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, 'c.cir')
        open(f, 'w').write(text)
        r = subprocess.run(['ngspice', '-b', f], capture_output=True, text=True, timeout=timeout, cwd=d)
        out = r.stdout + r.stderr
        files = {n: open(os.path.join(d, n)).read() for n in os.listdir(d) if n.endswith('.txt')}
        return out, files


def wrdata(cols, path='o.txt'):
    return f'.control\nset wr_singlescale\nset wr_vecnames\noption numdgt=7\nrun\nwrdata {path} {" ".join(cols)}\n.endc\n'


def load(txt):
    lines = txt.strip().splitlines()
    names = lines[0].split()
    data = np.array([[float(v) for v in l.split()] for l in lines[1:]])
    return names, data


if __name__ == '__main__':
    import sys
    if len(sys.argv) > 1 and sys.argv[1] == 'op':
        nodes = ['n21', 'n23', 'n24', 'n29', 'n31', 'n34', 'n15', 'n40', 'n32', 'n35', 'n45', 'n47', 'n19', 'n49',
                 'brown', 'q6e', 'n30', 'n43', 'n46', 'n55', 'n57', 'n61', 'n64', 'p7', 'p18', 'p21', 'c4', 'n53', 'n52']
        out, files = run(netlist(source='Vs src 0 DC 0', analysis='.control\nop\nprint ' +
                                 ' '.join(f'v({n})' for n in nodes) + ' @Q6[ic] @Q2[ic] @Q3[ic] @Q4[ic] @Q7[ic]\n.endc'))
        print('\n'.join(l for l in out.splitlines() if '=' in l))
