#!/bin/zsh
# Re-export all printable STLs + preview renders after editing cad/tilt_car.scad
# Usage:  ./export.sh            (uses `openscad` on PATH, or the OpenSCAD.app / mounted DMG)
cd "${0:A:h}"
O=$(command -v openscad || ls /Applications/OpenSCAD*.app/Contents/MacOS/OpenSCAD /Volumes/OpenSCAD/OpenSCAD*.app/Contents/MacOS/OpenSCAD 2>/dev/null | head -1)
[[ -x "$O" ]] || { echo "OpenSCAD not found. Install it (brew install --cask openscad) or mount the DMG."; exit 1; }
mkdir -p stl renders
for p in chassis deck caster_ring caster_ball cam_mount; do
  "$O" -D "part=\"$p\"" -o "stl/$p.stl" cad/tilt_car.scad 2>&1 | grep -E "WARNING|ERROR"
  echo "stl/$p.stl"
done
"$O" -o renders/assembly_iso.png --imgsize=1200,850 --colorscheme=Tomorrow --camera=55,0,40,62,0,215,460 cad/tilt_car.scad 2>/dev/null
"$O" -o renders/front_iso.png    --imgsize=1200,850 --colorscheme=Tomorrow --camera=60,0,40,60,0,40,440  cad/tilt_car.scad 2>/dev/null
"$O" -D 'part="assembly_open"' -o renders/lower_deck.png --imgsize=1200,850 --colorscheme=Tomorrow --camera=45,0,25,55,0,145,370 cad/tilt_car.scad 2>/dev/null
echo "renders updated"
