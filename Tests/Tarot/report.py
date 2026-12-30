"""Read two live telemetry blocks via the DAPLink memory AP. Never halt or reset."""
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build_tarot"
ELF = BUILD / "STM32G474VET6_LCD.elf"
NAMES = ("-", "THE MOON", "THE SUN", "THE STAR", "THE HERMIT", "WHEEL OF FORTUNE",
         "THE TOWER", "JUSTICE", "THE WORLD")


def addresses():
    table = subprocess.check_output(["arm-none-eabi-nm", "-S", ELF], text=True)
    result = {}
    for name, size in (("imu", 76), ("tarot", 72)):
        m = re.search(r"^([0-9a-f]+) ([0-9a-f]+) B g_" + name + r"_diag$", table, re.M)
        if not m or int(m[2], 16) != size or not 0x20000000 <= int(m[1],16) <= 0x20020000-size:
            raise SystemExit("Unexpected diagnostics layout. Build APP=tarot first.")
        result[name] = (int(m[1],16),size)
    return result


def read():
    blocks = addresses()
    with tempfile.TemporaryDirectory(dir=BUILD) as work:
        cmd = ["openocd", "-f", "interface/cmsis-dap.cfg"]
        for c in ("transport select swd", "adapter speed 1000",
                  "swd newdap board cpu -expected-id 0x2ba01477",
                  "dap create board.dap -chain-position board.cpu",
                  "target create board.mem mem_ap -dap board.dap -ap-num 0",
                  "gdb_port disabled", "tcl_port disabled", "telnet_port disabled", "init"):
            cmd.extend(["-c",c])
        for i in range(2):
            if i:
                cmd.extend(["-c", "sleep 2000"])
            for name, (address,size) in blocks.items():
                cmd.extend(["-c",f"dump_image {name}{i}.bin 0x{address:08x} {size}"])
        run = subprocess.run([*cmd,"-c","shutdown"],cwd=work,stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT,text=True,timeout=12)
        if run.returncode:
            raise SystemExit(run.stdout)
        for i in range(2):
            imu = struct.unpack("<5Ii6I4i6h",(Path(work)/f"imu{i}.bin").read_bytes())
            app = struct.unpack("<8I2i8I",(Path(work)/f"tarot{i}.bin").read_bytes())
            yield imu,app


if __name__ == "__main__":
    (imu,a),(imu,b) = list(read())
    ms = (b[0] - a[0]) & 0xffffffff
    if not ms or ms>5000 or b[10] not in range(1,len(NAMES)):
        raise SystemExit("No valid running Tarot counters. Check flashed firmware and ELF.")
    print(f"SCL=PA{imu[0]} SDA=PA{imu[1]} addr=0x{imu[2]:02X} ID=0x{imu[3]:02X} "
          f"status=0x{imu[4]:02X} error={imu[5]} config={imu[11]} B")
    print(f"Accel (raw) {imu[16:19]}  gyro (raw) {imu[19:22]}  "
          f"pose=({b[8]/1000:+.3f}, {b[9]/1000:+.3f})")
    print(f"{NAMES[b[10]]}  flips={b[11]} deals={b[12]} centres={b[13]} buttons={b[17]}")
    print(f"{b[1]} frames, {b[6]} samples, {(b[1]-a[1])*1000/ms:.2f} FPS, "
          f"{(b[6]-a[6])*1000/ms:.2f} Hz, max gap {b[15]} ms, "
          f"DMA errors {b[3]}, IMU errors {b[7]}")
    if not (imu[3]==0x24 and imu[4]&15==1 and b[4] and b[5] and b[1]>a[1]
            and b[6]>a[6] and a[3]==b[3] and a[7]==b[7]):
        raise SystemExit("Check sensor, calibration and display transfer.")
