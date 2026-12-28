#!/usr/bin/env python3
"""Screenshots of the launcher and every VR menu, for the README.

    python tools/screenshots/make_screenshots.py              everything, into screenshots/out
    python tools/screenshots/make_screenshots.py --menus      VR menus only
    python tools/screenshots/make_screenshots.py --launcher   launcher only

Needs Pillow. The VR menus also need a C++17 compiler: g++, clang++, or Visual Studio (found automatically).
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
MENU = REPO / "L4D2VR" / "menu"
SOURCES = ["settings_panel.cpp", "save_list.cpp", "canvas.cpp"]
# the pictures the README shows
README_SHOTS = ["main-menu.png", "launcher-ready.png", "pause-menu.png", "pause-settings-1-comfort.png"]
PREV_WIDTH, GAP = 660, 40       # as in settings_panel.h: the previous screen is shown 660 panel pixels wide


def compile_harness(build: Path) -> Path:
    exe = build / ("menu_shots.exe" if os.name == "nt" else "menu_shots")
    sources = [str(HERE / "menu_shots.cpp")] + [str(MENU / s) for s in SOURCES]
    for cc in ("g++", "clang++"):
        if shutil.which(cc):
            static = ["-static"] if os.name == "nt" else []
            subprocess.run([cc, "-std=c++17", "-O2", "-w", *static, f"-I{MENU}", *sources, "-o", str(exe)], check=True)
            return exe
    quoted = " ".join(f'"{s}"' for s in sources)
    cl = f'cl /nologo /std:c++17 /O2 /EHsc /utf-8 /w /I"{MENU}" {quoted} /Fe:"{exe}"'
    if not shutil.which("cl"):
        vswhere = Path(os.environ.get("ProgramFiles(x86)", "")) / "Microsoft Visual Studio/Installer/vswhere.exe"
        root = ""
        if vswhere.is_file():
            root = subprocess.run([str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
                                  capture_output=True, text=True).stdout.strip()
        if not root:
            sys.exit("No C++ compiler found. Install g++ or Visual Studio's C++ tools, or use --launcher.")
        cl = f'call "{root}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul && {cl}'
    batch = build / "build.bat"
    batch.write_text(f"@echo off\n{cl}\n", encoding="mbcs")
    subprocess.run(["cmd", "/c", str(batch)], cwd=build, check=True)
    return exe


def load(path: Path) -> Image.Image:
    with open(path, "rb") as f:
        w, h = map(int, f.readline().split())
        return Image.frombytes("RGBA", (w, h), f.read())


def background(path: Path, size) -> Image.Image:
    """The background, scaled to cover `size` and cropped in the middle."""
    img = Image.open(path).convert("RGBA")
    k = max(size[0] / img.width, size[1] / img.height)
    img = img.resize((round(img.width * k), round(img.height * k)), Image.LANCZOS)
    x, y = (img.width - size[0]) // 2, (img.height - size[1]) // 2
    return img.crop((x, y, x + size[0], y + size[1]))


def scene(raw: Path, name: str, bg: Path, size) -> Image.Image:
    """The panels laid out flat. The one in focus is always dead centre; the others sit left and right of it."""
    mid = load(raw / f"{name}.mid.rgba")
    reach = mid.width + 2 * (PREV_WIDTH + GAP)
    k = min(size[0] * 0.96 / reach, size[1] * 0.88 / mid.height)
    out = background(bg, size)

    def place(img, width, offset):
        """Puts what is drawn on `img` half way down, `offset` panel pixels beside the centre of the picture.
        Panels have empty room in them, so the drawn part is measured rather than the whole canvas."""
        w = round(width * k)
        img = img.resize((w, round(img.height * w / img.width)), Image.LANCZOS)
        box = img.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()
        y = (size[1] - (box[3] - box[1])) // 2 - box[1]
        if offset:
            x = round(size[0] / 2 + offset * k - w / 2)
        else:                                   # the panel in focus: centred by what you see of it
            x = (size[0] - (box[2] - box[0])) // 2 - box[0]
        out.alpha_composite(img, (x, y))

    place(mid, mid.width, 0)
    prev, side = raw / f"{name}.prev.rgba", raw / f"{name}.side.rgba"
    if prev.is_file():
        place(load(prev), PREV_WIDTH, -(mid.width / 2 + GAP + PREV_WIDTH / 2))
    if side.is_file():
        img = load(side)
        place(img, img.width, mid.width / 2 + GAP + img.width / 2)
    return out.convert("RGB")


def render_menus(out: Path, bg: Path, size) -> list:
    made = []
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)
        print("Compiling the menu renderer...")
        exe = compile_harness(build)
        raw = build / "raw"
        raw.mkdir()
        subprocess.run([str(exe), str(raw)], check=True)
        for mid in sorted(raw.glob("*.mid.rgba")):
            name = mid.name[:-len(".mid.rgba")]
            path = out / f"{name}.png"
            if name in ("extra-hint-icons", "extra-settings-tab", "extra-zoom-screen"):
                load(mid).save(path)        # parts, not screens: keep them see-through
            else:
                scene(raw, name, bg, size).save(path)
            made.append(path)
            print("  " + path.name)
    return made


def contact_sheet(files: list, out: Path) -> None:
    cols, cell_w, cell_h, label = 4, 480, 270, 24
    rows = -(-len(files) // cols)
    sheet = Image.new("RGB", (cols * cell_w, rows * (cell_h + label)), "black")
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.truetype(str(REPO / "launcher/assets/fonts/BarlowCondensed-Regular.ttf"), 18)
    for i, path in enumerate(files):
        x, y = i % cols * cell_w, i // cols * (cell_h + label)
        img = Image.open(path).convert("RGBA")
        img.thumbnail((cell_w - 6, cell_h - 6), Image.LANCZOS)
        sheet.paste(img, (x + (cell_w - img.width) // 2, y + (cell_h - img.height) // 2), img)
        draw.text((x + 6, y + cell_h), path.stem, font=font, fill="white")
    sheet.save(out / "sheet.png")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--menus", action="store_true", help="VR menus only")
    ap.add_argument("--launcher", action="store_true", help="launcher only")
    ap.add_argument("--readme", action="store_true", help="also copy the README's pictures into imgs/")
    ap.add_argument("--out", type=Path, default=HERE / "out")
    ap.add_argument("--background", type=Path, default=HERE / "MenuBG.png")
    ap.add_argument("--size", default="1920x1080", help="size of the in-game pictures")
    ap.add_argument("--launcher-scale", type=float, default=1.5)
    args = ap.parse_args()
    size = tuple(int(v) for v in args.size.lower().split("x"))
    args.out.mkdir(parents=True, exist_ok=True)

    files, failed = [], False
    if args.menus or not args.launcher:
        files += render_menus(args.out, args.background, size)
    if args.launcher or not args.menus:
        try:
            import launcher_shots
            files += launcher_shots.render(REPO, args.out, args.launcher_scale)
        except Exception as exc:        # no Tk or no desktop: keep the menu pictures
            failed = True
            print(f"Launcher screenshots failed: {type(exc).__name__}: {exc}")
    if files:
        contact_sheet(files, args.out)
        print(f"\n{len(files)} pictures and sheet.png in {args.out}")
    if args.readme:
        for path in files:
            if path.name in README_SHOTS:
                shutil.copy2(path, REPO / "imgs" / path.name)
                print(f"  imgs/{path.name} updated")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
