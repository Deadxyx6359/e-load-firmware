"""Builds docs/E-Load_Firmware_Guide.pdf from guide.html.

    python docs/build_guide.py

What it does:
  1. Renders the Graphviz diagrams in docs/diagrams/*.dot to SVG
  2. Fills the placeholders in guide.html with content taken straight from
     the source code, so the guide always matches the firmware:
       {{CONFIG_TABLE}}          every #define in Core/Inc/eload_config.h
       {{API_REFERENCE}}         every public function in the module headers
       {{CODE:file.c:Function}}  the source of one function
       {{CODE:file.c:Function:N}} only its first N lines
  3. Prints the page to PDF with Microsoft Edge (headless)

Needs: Python 3, Graphviz (dot.exe) and Microsoft Edge. No extra packages.
"""
import html
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
INC = os.path.join(ROOT, "Core", "Inc")
SRC = os.path.join(ROOT, "Core", "Src")
OUT_HTML = os.path.join(HERE, "_guide_built.html")
OUT_PDF = os.path.join(HERE, "E-Load_Firmware_Guide.pdf")

DOT = shutil.which("dot") or r"C:\Program Files\Graphviz\bin\dot.exe"
EDGE_CANDIDATES = [
    r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
]

# Plain-language meaning of every setting in eload_config.h
CONFIG_MEANING = {
    "ELOAD_SIMULATION": "1 = the VMON / IMON / NTC readings come from the software model in sim_load.c (no PCB needed). 0 = read the real pins. The outputs (DAC, LOAD_EN, fan) are always real.",
    "ELOAD_TOGGLE_FITTED": "1 = the front-panel ON/OFF toggle is wired to D4 and turning it OFF shuts the load down. 0 = not wired (the schematic still has it in the 12 V line); shut down from the menu instead.",
    "ELOAD_NTC_CODE_INCL": "1 = include all temperature code (heatsink trips, junction estimate, sensor-fault check, temperature-based fan curve). 0 = leave it out.",
    "ELOAD_FAN_FITTED": "1 = a fan driver transistor is on D9, so the firmware controls fan speed. 0 = the fan is wired straight to 12 V and always runs; the firmware reports it as 100 %.",
    "ELOAD_FW_VERSION": "Version text shown on the boot screen and in the serial banner.",
    "CTRL_RATE_HZ": "How many times a second the control loop runs. Must match TIM6 in CubeMX (170 MHz / 170 / 1000 = 1000 Hz).",
    "CTRL_DT_S": "Length of one control tick in seconds (1 / CTRL_RATE_HZ). Used for ramping, the trim and amp-hour counting.",
    "UI_LIVE_REFRESH_MS": "How often screens with live numbers are redrawn.",
    "UI_VCOM_MS": "Longest time the display may go without a VCOM flip (the Sharp panel needs one about every second).",
    "LOAD_DETECT_MS": "How long the DUT voltage must be above V_PRESENT_V before WAIT_FOR_LOAD moves on.",
    "DISCONNECT_MS": "How long voltage AND current must be gone before the DUT counts as unplugged.",
    "ENCODER_RETRY_MS": "If the encoder is not answering, how often to try finding it again.",
    "N_CH": "Number of parallel MOSFET channels.",
    "SHUNT_OHMS": "Current-sense resistor in each channel (RS1-RS3).",
    "IMON_GAIN": "Gain of each current-monitor amplifier (U1B): 1 + R15/R12.",
    "SET_DIVIDER": "How much the setpoint divider shrinks the DAC voltage: (R20 + R27) / R27.",
    "VMON_RATIO": "Fraction of the DUT voltage that reaches the VMON pin: R29 / (R24 + R29).",
    "DAC_V_PER_A": "DAC volts needed per amp of TOTAL current (shunt x divider / channels = about 1.013 V/A).",
    "NTC_R_FIXED": "Fixed resistor on top of each thermistor divider (R28 and its copies).",
    "NTC_R25": "Thermistor resistance at 25 C.",
    "NTC_BETA": "Thermistor beta value (from its datasheet; 3950 is typical).",
    "N_NTC": "How many thermistors are fitted: 1 = heatsink 1 only, 3 = one per heatsink (J1 pins 10-12).",
    "I_MAX": "Highest total current the load will draw (spec: 3 A).",
    "V_MAX": "Highest DUT voltage in the spec (24 V). Also the top of the UV-cutoff range.",
    "P_MAX": "Highest total power (I_MAX x V_MAX = 72 W). The Power limit setting can only go lower.",
    "P_CH_MAX": "Power rating per MOSFET (Ashley: 24 W). Channel over-power trips at 1.15 x this.",
    "V_TRIP": "Over-voltage trip level.",
    "I_CH_TRIP": "Any single channel above this trips Channel over-current.",
    "TJ_MAX_C": "Highest allowed MOSFET junction temperature (target, not the 150 C absolute maximum).",
    "THETA_JC_CS": "Thermal resistance from junction to heatsink: junction-case 0.31 + case-sink 0.21 C/W.",
    "THETA_SA": "Heatsink to air thermal resistance (Ohmite C2A-XT4-46E, still air). Used by the simulator.",
    "T_SINK_WARN_C": "Heatsink temperature that ends a thermal test early.",
    "T_SINK_TRIP_C": "Heatsink over-temperature trip.",
    "T_AMBIENT_DESIGN_C": "Ambient temperature assumed when the thermal test works out the maximum power.",
    "V_PRESENT_V": "A DUT counts as connected above this voltage.",
    "SLEW_A_PER_S": "How fast the current is allowed to ramp to a new value.",
    "TRIM_KI": "How fast the closed-loop trim corrects errors (per second).",
    "TRIM_LIMIT_A": "Largest correction the trim may add or remove.",
    "FAN_MIN_PCT": "Lowest fan duty that still spins a fan (fan curve, when a fan driver is fitted).",
    "FAN_START_C": "Heatsink temperature where the fan starts to speed up.",
    "FAN_FULL_C": "Heatsink temperature for 100 % fan.",
    "SEQ_MAX_POINTS": "Most points stored for one sweep, profile or thermal test.",
    "OV_TRIP_MS": "Over-voltage must last this long to trip.",
    "OC_TRIP_MS": "Over-current (total or one channel) must last this long to trip.",
    "OP_TRIP_MS": "Over-power (total or one channel) must last this long to trip.",
    "OT_TRIP_MS": "Over-temperature or a broken thermistor must last this long to trip.",
    "REG_TRIP_MS": "More current than commanded must last this long to trip.",
    "NOCUR_TRIP_MS": "Voltage present but almost no current must last this long to trip.",
    "IMBAL_TRIP_MS": "A channel far from its 1/3 share must last this long to trip.",
    "UNCMD_TRIP_MS": "Current while the output is off must last this long to trip.",
    "UNCMD_CURRENT_A": "Current that counts as 'flowing' while the output is off.",
    "REG_MARGIN_A": "Allowed excess over the command before 'Current too high' (plus 10 % of the command).",
    "IMBAL_MARGIN_A": "Allowed difference from the 1/3 share before 'Channel imbalance' (plus 10 % of the share).",
}

MODULES = ["board", "sim_load", "measure", "control", "sequencer", "settings",
           "app", "screens", "ui", "datalog", "console", "sharp_lcd", "ano_input", "seesaw"]


def esc(s):
    return html.escape(s, quote=False)


def render_diagrams():
    ddir = os.path.join(HERE, "diagrams")
    for name in os.listdir(ddir):
        if name.endswith(".dot"):
            src = os.path.join(ddir, name)
            dst = src[:-4] + ".svg"
            subprocess.run([DOT, "-Tsvg", "-o", dst, src], check=True)
            print("diagram:", name)


def config_table():
    text = open(os.path.join(INC, "eload_config.h"), encoding="utf-8").read()
    # join a /* comment */ that spills onto the next line
    text = re.sub(r"/\*(.*?)\*/", lambda m: "//" + " ".join(m.group(1).split()), text, flags=re.S)
    rows = []
    section = ""
    for line in text.splitlines():
        sec = re.match(r"\s*//\s*-+\s*(.+?)\s*-+\s*$", line)
        if sec:
            section = sec.group(1)
            rows.append(f'<tr class="sec"><td colspan="3">{esc(section)}</td></tr>')
            continue
        m = re.match(r"\s*#define\s+(\w+)\s+(.*?)\s*(?://(.*))?$", line)
        if not m or m.group(1) == "ELOAD_CONFIG_H":
            continue
        name, value, note = m.group(1), m.group(2).strip(), (m.group(3) or "").strip()
        meaning = CONFIG_MEANING.get(name, note)
        rows.append(f"<tr><td><code>{esc(name)}</code></td><td><code>{esc(value)}</code></td>"
                    f"<td>{esc(meaning)}</td></tr>")
    return ('<table class="cfg"><colgroup><col style="width:27%"><col style="width:23%"><col></colgroup><thead><tr><th>Name</th><th>Value</th><th>What it means</th></tr></thead>'
            "<tbody>" + "\n".join(rows) + "</tbody></table>")


def comment_above(lines, idx):
    """Text of the /* ... */ or // comment that ends on the line just above idx."""
    k = idx - 1
    if k < 0:
        return ""
    block = []
    if lines[k].strip().endswith("*/"):
        while k >= 0:
            block.insert(0, lines[k])
            if "/*" in lines[k]:
                break
            k -= 1
    else:
        while k >= 0 and lines[k].strip().startswith("//"):
            block.insert(0, lines[k])
            k -= 1
    text = " ".join(block)
    text = text.replace("/*", " ").replace("*/", " ").replace("//", " ")
    text = re.sub(r"(^|\s)\*(\s|$)", " ", text)
    return " ".join(text.split())


def split_comment(line):
    """(code, comment) for one header line with an optional trailing comment."""
    m = re.match(r"(.*?)\s*(?:/\*(.*?)\*/|//(.*))\s*$", line)
    if not m:
        return line.strip(), ""
    return m.group(1).strip(), " ".join((m.group(2) or m.group(3) or "").split())


def api_reference():
    out = []
    for mod in MODULES:
        path = os.path.join(INC, mod + ".h")
        if not os.path.exists(path):
            continue
        lines = open(path, encoding="utf-8").read().splitlines()
        funcs = []
        i = 0
        while i < len(lines):
            line = lines[i]
            if re.match(r"^[A-Za-z_][\w\s\*]*\b\w+\s*\(", line) and not line.startswith(("#", "typedef", "static")):
                first = i
                proto, trailing = split_comment(line)
                while not proto.endswith(";") and i + 1 < len(lines):
                    i += 1
                    more, trailing = split_comment(lines[i])
                    proto += " " + more
                funcs.append((re.sub(r"\s+", " ", proto), comment_above(lines, first) or trailing))
            i += 1
        if not funcs:
            continue
        rows = "\n".join(f"<tr><td><code>{esc(p)}</code></td><td>{esc(c)}</td></tr>" for p, c in funcs)
        out.append(f'<h3 class="api">{mod}.h</h3><table class="api"><tbody>{rows}</tbody></table>')
    return "\n".join(out)


def extract_function(fname, func, max_lines=None):
    lines = open(os.path.join(SRC, fname), encoding="utf-8").read().splitlines()
    pat = re.compile(r"^(static\s+)?[A-Za-z_][\w\s\*]*\b" + re.escape(func) + r"\s*\(")
    for i, line in enumerate(lines):
        if pat.match(line) and not line.rstrip().endswith(";"):
            depth = 0
            seen = False
            body = []
            for line2 in lines[i:]:
                body.append(line2)
                depth += line2.count("{") - line2.count("}")
                if "{" in line2:
                    seen = True
                if seen and depth == 0:
                    break
            if max_lines and len(body) > max_lines:
                body = body[:max_lines] + ["  /* ... */"]
            return "\n".join(body)
    raise SystemExit(f"function {func} not found in {fname}")


def fill(template):
    template = template.replace("{{CONFIG_TABLE}}", config_table())
    template = template.replace("{{API_REFERENCE}}", api_reference())

    def code(m):
        parts = m.group(1).split(":")
        n = int(parts[2]) if len(parts) > 2 else None
        src = extract_function(parts[0], parts[1], n)
        cls = "code long" if len(src.splitlines()) > 30 else "code"
        return f'<pre class="{cls}"><span class="file">{parts[0]}</span>{esc(src)}</pre>'
    return re.sub(r"\{\{CODE:([^}]+)\}\}", code, template)


def print_pdf():
    edge = next((p for p in EDGE_CANDIDATES if os.path.exists(p)), None)
    if edge is None:
        raise SystemExit("Microsoft Edge not found")
    profile = tempfile.mkdtemp(prefix="edge_pdf_")
    url = "file:///" + OUT_HTML.replace("\\", "/")
    cmd = [edge, "--headless=new", "--disable-gpu", "--no-first-run", f"--user-data-dir={profile}",
           "--no-pdf-header-footer", "--generate-pdf-document-outline",
           "--virtual-time-budget=8000", f"--print-to-pdf={OUT_PDF}", url]
    subprocess.run(cmd, check=True, timeout=180)
    shutil.rmtree(profile, ignore_errors=True)
    print("PDF:", OUT_PDF, os.path.getsize(OUT_PDF) // 1024, "KB")


def main():
    render_diagrams()
    template = open(os.path.join(HERE, "guide.html"), encoding="utf-8").read()
    open(OUT_HTML, "w", encoding="utf-8").write(fill(template))
    if "--html-only" not in sys.argv:
        print_pdf()


if __name__ == "__main__":
    main()
