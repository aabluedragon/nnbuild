#!/usr/bin/env bash
# Check the actual scale seen by a late-joining Duke player, across
# snapshots and the switch from the overlay to the textured automap.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
python3 "$here/../../lagcomp/room.py" "$work/square.map" --contact

# A browser can discard its WebGL buffer after presenting a frame.
# Retain it for readback when the test callback runs between two swaps.
retain='const getContext=HTMLCanvasElement.prototype.getContext;
HTMLCanvasElement.prototype.getContext=function(type, options) {
    if(type.includes("webgl")) options={...options,preserveDrawingBuffer:true};
    return getContext.call(this,type,options);
}'

# The textured floor of this empty room is a square on a black screen.
# Sample the width of its middle row on consecutive browser frames so
# a single lucky picture between two resets cannot pass the test.
sample='(async()=>{
    const canvas=document.querySelector("#canvas"), line=document.createElement("canvas");
    line.width=canvas.width; line.height=1;
    const ctx=line.getContext("2d",{willReadFrequently:true});
    const sizes=[];
    for(let i=0;i<36;i++){
        await new Promise(r=>requestAnimationFrame(r));
        const w=canvas.width;
        ctx.drawImage(canvas,0,canvas.height>>1,w,1,0,0,w,1);
        const row=ctx.getImageData(0,0,w,1).data;
        let lit=0;
        for(let x=0;x<w;x++) if(row[4*x]>22) ++lit;
        sizes.push(lit/w);
    }
    return [Math.min(...sizes), Math.max(...sizes)];
})().catch(err=>String(err))'
WORK="$work" MP_MAP="$work/square.map" bash "$here/web_mp.sh" zoom wt \
    --startnow -m -masteraddr 127.0.0.1:9 -- "init:$retain" wait:match s3 \
    key:Tab s0.5 hold:Minus:2 key:Tab s0.5 "eval:$sample" \
    hold:Equal:2 s0.5 "eval:$sample" > "$work/summary"
python3 - "$(cat "$work/run-last.txt")/out/console.txt" <<'PY'
import json, re, sys
from pathlib import Path
log = Path(sys.argv[1]).read_text(errors="replace")
samples = [json.loads(v) for v in re.findall(r"^.*=> (\[[\d.,]+\])$", log, re.M)]
if len(samples) != 2:
    raise SystemExit("missing automap samples\n" + "\n".join(l[:400] for l in log.splitlines() if "=> " in l)[-1200:])
small, large = samples
print("Automap width at minimum and maximum zoom", small, large)
if not (.02 < small[0] <= small[1] < .25 and large[0] > .6
        and small[1] - small[0] < .02 and large[1] - large[0] < .02):
    raise SystemExit("automap disappeared, flickered or ignored zoom")
PY
