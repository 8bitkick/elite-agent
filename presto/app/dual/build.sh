#!/bin/bash
# Build the two linked images and one web-installable BBC package.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
TOP="$(cd "$HERE/../../.." && pwd)"
OUT="$HERE/../build/dual"
mkdir -p "$OUT"
export ELITE_VERSION=${ELITE_VERSION:-bbc-auto-20261215}
export API_DIR="$TOP/presto/api"
export PAIR_PLAYER="$OUT/cplayer"
mkdir -p "$PAIR_PLAYER"
# PT_CALL uses __LINE__ as the saved program counter. Apply the Model B
# changes to a private source copy so both machines retain their tested IDs.
cp "$TOP"/cplayer/*.[ch] "$PAIR_PLAYER/"
(cd "$OUT" && patch -s -F 0 -p1 < "$HERE/model-b.patch")
PAIR_MACHINE=master PAIR_OFFSET=4096 bash "$HERE/../build.sh" --out="$OUT/master"
size=$(wc -c < "$OUT/master/elite-agent.bin")
PAIR_MACHINE=beeb PAIR_OFFSET=$((4096 + (size + 4095) / 4096 * 4096)) \
    bash "$HERE/../build.sh" --out="$OUT/beeb"
python3 "$HERE/pair.py" "$OUT" "$ELITE_VERSION"
