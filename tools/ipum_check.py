"""ipum_check.py OUTDIR: decodes each OUTDIR/*.m1v (written by tools/ipum_check.cpp) with FFmpeg and compares the
picture with the port's own decoding beside it (OUTDIR/*.yuv). Both decoders read the same bits; they may differ by the
IDCT's rounding only. Prints the largest difference and the PSNR between them per stream; fails past 1 dB of 50.
"""
import math
import pathlib
import subprocess
import sys


def main() -> int:
    out = pathlib.Path(sys.argv[1])
    worst = 1e9
    for m1v in sorted(out.glob("*.m1v")):
        ours = m1v.with_suffix(".yuv").read_bytes()
        theirs = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(m1v), "-f", "rawvideo", "-pix_fmt",
                                 "yuv420p", "-"], capture_output=True, check=True).stdout
        if len(theirs) != len(ours):
            print(f"{m1v.name}: FFmpeg gave {len(theirs)} bytes, expected {len(ours)}")
            worst = 0
            continue
        se = sum((a - b) ** 2 for a, b in zip(ours, theirs))
        peak = max(abs(a - b) for a, b in zip(ours, theirs))
        psnr = 99.0 if se == 0 else 10 * math.log10(255 * 255 / (se / len(ours)))
        worst = min(worst, psnr)
        print(f"{m1v.name}: largest difference {peak}, PSNR {psnr:.1f} dB")
    print(f"worst {worst:.1f} dB")
    return 0 if worst >= 49 else 1


if __name__ == "__main__":
    sys.exit(main())
