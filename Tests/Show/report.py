"""Live Photon counters. A command, if supplied, goes only to the test mailbox."""
import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build_show"
ELF = BUILD / "STM32G474VET6_LCD.elf"
ACTIONS = {"next":1, "prev":2, "enter":3, "back":4}
MODES = ["HOME","MOVIE","TAROT","BENCH"]
REELS = ["Perspective","Rasterizer","UV Mapping","Ray Tracing","Triangles","Particles"]
MAGIC = 0x50484f31


def symbols():
    data = subprocess.check_output(["arm-none-eabi-nm","-S",ELF],text=True)
    result = {}
    for name, size in (("g_show",160), ("g_tarot_diag",72), ("g_fontbench",1760)):
        m = re.search(r"^([0-9a-f]+) ([0-9a-f]+) B " + name + "$", data, re.M)
        if not m or int(m[2],16)!=size or not 0x20000000<=int(m[1],16)<=0x20020000-size:
            raise SystemExit("Build APP=show first. Unexpected symbol layout.")
        result[name] = (int(m[1],16),size)
    return result


def capture(actions, delay):
    blocks = symbols()
    base = blocks["g_show"][0]
    commands = ["transport select swd", "adapter speed 1000",
                "swd newdap board cpu -expected-id 0x2ba01477",
                "dap create board.dap -chain-position board.cpu",
                "target create board.mem mem_ap -dap board.dap -ap-num 0",
                "gdb_port disabled", "tcl_port disabled", "telnet_port disabled", "init"]
    # Refuse the write unless this ABI is already active and its tick advances.
    if actions:
        commands += [f"set first [lindex [read_memory {base+8} 32 1] 0]", "sleep 160",
                     f"if {{[lindex [read_memory {base+8} 32 1] 0] == $first}} {{error stopped}}"]
    for a in actions:
        commands += [f"if {{[lindex [read_memory {base} 32 1] 0] != {MAGIC}}} {{error wrong_app}}",
                     f"if {{[lindex [read_memory {base+4} 32 1] 0] != 0}} {{error busy}}",
                     f"mww {base+4} {ACTIONS[a]}", "sleep 320"]
    if delay:
        commands += [f"sleep {int(delay*1000)}"]
    for name,(address,size) in blocks.items():
        commands += [f"dump_image {name}.bin 0x{address:08x} {size}"]
    cmd = ["openocd", "-f", "interface/cmsis-dap.cfg"]
    for c in [*commands, "shutdown"]:
        cmd.extend(["-c", c])
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        run = subprocess.run(cmd, cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, timeout=15+delay+len(actions))
        if run.returncode:
            raise SystemExit(run.stdout)
        values = [struct.unpack(f"<{size//4}I",(Path(folder)/(name+".bin")).read_bytes())
                  for name,(_,size) in blocks.items()]
    if values[0][0]!=MAGIC or values[0][3]>=4:
        raise SystemExit("No running Photon diagnostic block.")
    return values


def report(d, tarot, bench):
    print(f"Uptime {d[2]} ms | {MODES[d[3]]} selected {d[4]+1} | "
          f"actions {d[14]} switches {d[13]} | DMA errors {d[8]} retries {d[9]}")
    print(f"Flash {d[12]} B | static {bench[413]} B | "
          f"stack watermark {d[10]} B | RAM {d[11]/10:.1f}%")
    print(f"MV {d[6]} frames | {d[7]/10:.1f} fps (last update) | last reel {d[5]+1} | wraps {d[15]}")
    print("Reel            Frames      FPS   Render ms   Pump ms   Wire %")
    for i,title in enumerate(REELS):
        n,elapsed,draw,pump=d[16+4*i:20+4*i]
        if n and elapsed:
            fps=n*1e6/elapsed
            print(f"{title:15} {n:6} {fps:8.2f} {draw/n/1000:11.2f} {pump/n/1000:9.2f} "
                  f"{fps*280*240*16/425000:8.2f}")
    print(f"Tarot {tarot[1]} frames, {tarot[2]/10:.1f} FPS, IMU {tarot[4]} ready {tarot[5]} "
          f"{tarot[16]} Hz, {tarot[6]} samples, {tarot[7]} errors, {tarot[12]} deals")
    print(f"FontLab {bench[9]} glyphs, {bench[25]} frames, scene {bench[26]}, "
          f"{bench[27]/10:.1f} FPS, {bench[7]} errors, completed mask 0x{bench[30]:02x}")
    for i,name in enumerate(["Slide","Rotate","Scale","Flow","Dense"]):
        _,frames,elapsed=bench[247+23*i:250+23*i]
        if elapsed:
            print(f"  {name:8} {frames*bench[3]/elapsed:6.1f} FPS")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--keys", nargs="+", choices=ACTIONS, default=[])
    parser.add_argument("--wait", type=float, default=0, help="seconds after keys")
    args=parser.parse_args()
    report(*capture(args.keys, args.wait))
