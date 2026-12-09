#!/bin/zsh
# Re-slice both print projects for the Bambu Lab X2D (0.4 nozzle, Generic PLA) after the STLs change.
#   ./slice.sh
cd "${0:A:h}"; P=$PWD; F=$P/profiles/flat; ST=$P/../stl
BS=/Applications/BambuStudio.app/Contents/MacOS/BambuStudio
# The CLI ignores `inherits`, so profiles are flattened first (re-run if Bambu Studio updates its presets)
python3 profiles/flatten.py machine  "Bambu Lab X2D 0.4 nozzle"        profiles/flat/machine_x2d_04.json
python3 profiles/flatten.py filament "Generic PLA @BBL X2D 0.4 nozzle" profiles/flat/filament_generic_pla.json
python3 profiles/flatten.py process  profiles/tiltcar_fit_process.json  profiles/flat/process_fit.json
python3 profiles/flatten.py process  profiles/tiltcar_main_process.json profiles/flat/process_main.json
slice() { out=$1; proc=$2; shift 2
  # absolute --export-3mf path and no --outputdir: otherwise the CLI fails to write the 3mf
  "$BS" --arrange 1 --orient 0 --load-settings "$F/machine_x2d_04.json;$F/$proc" \
        --load-filaments "$F/filament_generic_pla.json" --slice 0 --export-3mf "$P/$out" "$@" >/dev/null 2>&1
  echo "$out: $(unzip -p "$P/$out" Metadata/plate_1.gcode | grep -m1 'total estimated time' | sed 's/.*total estimated time: //'), \
$(unzip -p "$P/$out" Metadata/plate_1.gcode | grep -m1 'total filament weight' | sed 's/.*: //') g"
}
slice 1_fit_test.gcode.3mf     process_fit.json  "$ST/cam_mount.stl" "$ST/caster_ring.stl" "$ST/caster_ball.stl"
slice 2_chassis_deck.gcode.3mf process_main.json "$ST/chassis.stl" "$ST/deck.stl"
