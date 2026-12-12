#!/bin/sh
# Regenerates tests/vectors.txt from the reference implementation
# (tools/compose.py) and the live presets file. Run from plugin/.
#   sh tests/gen_vectors.sh
# Each output line: <compose.py args> | <compose.py output>
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/.." && pwd)
ini="$root/presets/presets.ini"
out="$here/tests/vectors.txt"

names() { sed -n "/^\[$1\]/,/^\[/p" "$ini" | sed 's/;.*//' | grep '=' | cut -d= -f1 | tr -d ' \t'; }
presets=$(names presets)
busts=$(names bust_presets)

: > "$out"
emit() {
    printf '%s | %s\n' "$*" "$(python3 -I "$root/tools/compose.py" "$ini" "$@")" >> "$out"
}
for p in $presets; do
    emit "$p"
    emit "$p" scale=0.5
    emit "$p" scale=2.5
    emit "$p" scale=1.3 butt=0.2 hips=-0.15
    emit "$p" scale=2.5 butt=0.5 hips=0.5 thighs=0.5 calves=0.5
    emit "$p" scale=0.5 butt=-0.5 hips=-0.5 thighs=-0.5 calves=-0.5
    emit "$p" scale=1.7 thighs=0.35 calves=-0.05
done
# Bust presets on top of a few body presets, with bust scale and bust regions.
for b in $busts; do
    emit base bust_preset="$b"
    emit curvy bust_preset="$b" bust_scale=0.5
    emit big bust_preset="$b" bust_scale=2.5 breasts=0.5 cleavage=0.5
    emit dancer_bubble bust_preset="$b" bust_scale=1.3 breasts=-0.2 cleavage=-0.35 butt=0.1
done
emit base breasts=0.3 cleavage=-0.1
emit max scale=2.5 butt=0.5 hips=0.5 thighs=0.5 calves=0.5 breasts=0.5 cleavage=0.5
# Torso sliders, alone and with the named-figure bust presets (which set waist/torso controls too).
emit base waist=-0.5 belly=-0.5 torso=-0.5
emit base waist=0.5 belly=0.5 torso=0.5
emit curvy bust_preset=vicki waist=-0.25 belly=-0.2
emit dancer_full bust_preset=mandy bust_scale=1.4 torso=0.15 waist=0.1
emit max scale=2.5 bust_preset=max bust_scale=2.5 butt=0.5 hips=0.5 thighs=0.5 calves=0.5 breasts=0.5 cleavage=0.5 waist=0.5 belly=0.5 torso=0.5
# Play as: Vicki's and Mandy's own bodies ([character_bases]) under the presets and regions.
for c in vicki mandy; do
    emit base character=$c
    emit base character=$c bust_preset=base butt=0.2 waist=-0.2
    emit curvy character=$c scale=1.5 bust_preset=big bust_scale=1.2
    emit dancer_full character=$c bust_preset=$c breasts=0.3 hips=-0.1 torso=0.2
    emit max character=$c scale=2.5 bust_preset=max bust_scale=2.25 butt=0.5 thighs=-0.5 belly=-0.5
done
echo "wrote $(wc -l < "$out") vectors to $out"
