"""Create an offline viewer from the same per-pixel times as the PNG files."""

from base64 import b64encode
import json
from math import isfinite
import struct

from trim_border import CASES, OUT, FILL, INK, PAPER, prepare


def encode(res):
    # Each record is one 32-bit sample/contour code and one float64 time.
    # Zero color index identifies paint. The background requires no record.
    assert (res.width,res.height) == (260,260)
    data = bytearray()
    for y,row in enumerate(res.arrival):
        for x,t in enumerate(row):
            i = y*260+x
            if (res.fill[y] >> x) & 1:
                data.extend(struct.pack("<I", i))
            elif isfinite(t):
                data.extend(struct.pack("<Id", i+((res.owner[y][x]+1)<<24),t))
    return b64encode(data).decode("ascii")


def build(results):
    OUT.mkdir(exist_ok=True)
    shapes = {key:encode(res) for key,res in results.items()}
    page = HTML.replace("@DATA@",json.dumps(shapes)).replace("@COLORS@",json.dumps([PAPER,FILL,*INK]))
    (OUT/"preview.html").write_text(page,encoding="utf-8")


HTML = r"""<!doctype html>
<html lang="ja"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>縁取りの進み方</title>
<style>
*{box-sizing:border-box}body{background:#edf1f5;color:#1b3041;font:15px/1.6 system-ui,sans-serif;margin:0}
main{width:min(920px,94%);margin:5vh auto}h1{font-size:24px;letter-spacing:.03em;margin:0}
header,footer,.row{display:flex;align-items:center;justify-content:space-between;gap:10px}
header{margin-bottom:18px}small,footer{color:#495f70;font-size:13px}
article{display:grid;grid-template-columns: minmax(0,520px) minmax(300px,1fr);background:white;
border-radius:18px;overflow:hidden;box-shadow:0 6px 24px #122b4310}
canvas{display:block;width:100%;aspect-ratio:1;image-rendering:pixelated;cursor:crosshair;align-self:center}
section{padding:24px 26px}button,input{font:inherit;accent-color:#0077ad}
button{background:#f3f6f9;color:inherit;border:1px solid #d9e1e9;border-radius:7px;
padding:7px 11px;cursor:pointer;font-size:14px;font-weight:600}
button:hover{border-color:#0077ad}button[aria-pressed=true],#play{background:#006a9d;color:white;border-color:#006a9d}
nav{display:grid;grid-template-columns:repeat(3,1fr);gap:5px;margin:9px 0 24px}
nav button{font:600 14px/1.45 ui-monospace,monospace;padding-inline:0}
output{font-variant-numeric:tabular-nums}#pct{font-size:26px;font-weight:650}
input{width:100%;margin:12px 0 20px;cursor:pointer}#play{flex:1}
#info{margin:24px 0 0;padding-top:14px;border-top:1px solid #e1e8ef}
footer{margin-top:14px;flex-wrap:wrap}.dot{display:inline-block;width:10px;height:10px;border-radius:3px;margin-right:5px}
#legend{display:flex;gap:14px;flex-wrap:wrap}#probe{display:block;min-height:1.7em;font-size:13px;color:#495f70}
@media(max-width:760px){main{margin:18px auto;max-width:520px}article{display:flex;flex-direction:column}
section{padding:16px}nav{grid-template-columns:repeat(4,1fr);margin:6px 0 12px}h1{font-size:20px}
nav button{font-size:12px}#info{margin-top:12px}header small{font-size:12px}}
</style>
<main>
<header><h1>縁取りの進み方</h1><small>260 × 260 px　幅 30 px</small></header>
<article>
<canvas id="image" width="260" height="260" aria-label="縁取りのプレビュー"></canvas>
<section>
<small>形を選択</small><nav aria-label="形" id="shapes"></nav>
<div class="row"><label for="trim">描画の進み</label><output id="pct" for="trim"></output></div>
<input id="trim" type="range" value="36" min="0" max="100" step="0.01">
<div class="row"><button id="back">− 1%</button><button id="play">再生</button><button id="next">＋ 1%</button></div>
<div id="info">
<div class="row"><small>見えている縁取り</small><output id="count"></output></div>
<output id="probe"></output>
</div>
</section>
</article>
<footer><div id="legend"></div><span>画像にポインターを合わせると、画素の表示開始が分かります。</span></footer>
</main>
<script>
"use strict";
const cases=@DATA@, colors=@COLORS@;
const el=id=>document.getElementById(id), canvas=el("image"), ctx=canvas.getContext("2d"),
      rgba=ctx.createImageData(260,260), slider=el("trim"), play=el("play"),
      times=new Float64Array(67600), owner=new Uint8Array(67600);
let frame=0,probe=-1;
function inspect(){
  if(probe<0){el("probe").textContent="";return}
  const i=probe,x=i%260,y=Math.floor(i/260), c=owner[i];
  el("probe").textContent="("+x+", "+y+")　"+(c<2?(c?"塗り":"背景"):"輪郭 "+(c-1)+"　"+times[i].toFixed(4)+"% から");
}
function draw(){
  const f=Number(slider.value), dst=rgba.data;
  let n=0;
  for(let i=0;i<times.length;i++){
    const shown=f>0&&times[i]<=f;
    if(shown)n++;
    const c=colors[shown||owner[i]===1?owner[i]:0], k=4*i;
    dst[k]=c[0]; dst[k+1]=c[1]; dst[k+2]=c[2]; dst[k+3]=255;
  }
  ctx.putImageData(rgba,0,0);
  el("pct").textContent=f.toFixed(2)+"%";
  el("count").textContent=n.toLocaleString("ja-JP")+" px";
}
function select(key){
  const data=new DataView(Uint8Array.from(atob(cases[key]), c=>c.charCodeAt(0)).buffer);
  times.fill(Infinity); owner.fill(0);
  let max=1;
  for(let k=0;k<data.byteLength;){
    const v=data.getUint32(k,true), i=v&0xffffff, id=v>>>24;
    k+=4; owner[i]=id+1; max=Math.max(max,id+1);
    if(id){times[i]=data.getFloat64(k,true); k+=8}
  }
  el("legend").replaceChildren();
  for(let i=1;i<=max;i++){
    const label=document.createElement("span"), dot=document.createElement("i");
    dot.className="dot"; dot.style.backgroundColor="rgb("+colors[i].join(",")+")";
    label.append(dot,i===1?"塗り":"輪郭 "+(i-1)); el("legend").append(label);
  }
  for(const b of el("shapes").children)b.setAttribute("aria-pressed",String(b.textContent===key));
  draw(); inspect();
}
for(const name of Object.keys(cases)){
  const button=document.createElement("button");
  button.textContent=name; button.onclick=()=>select(name); el("shapes").append(button);
}
function stop(){cancelAnimationFrame(frame);frame=0;play.textContent="再生"}
play.onclick=()=>{
  if(frame){stop();return}
  const start=performance.now(), initial=Number(slider.value)%100;
  play.textContent="停止";
  function tick(now){
    slider.value=Math.min(100,initial+(now-start)/120);draw();
    if(+slider.value>=100)stop();else frame=requestAnimationFrame(tick);
  }
  frame=requestAnimationFrame(tick);
};
slider.oninput=()=>{stop();draw()};
el("back").onclick=()=>{stop();slider.value=Number(slider.value)-1;draw()};
el("next").onclick=()=>{stop();slider.value=Number(slider.value)+1;draw()};
canvas.onpointermove=canvas.onpointerdown=e=>{
  const box=canvas.getBoundingClientRect(),x=Math.floor(260*(e.clientX-box.left)/box.width),
        y=Math.floor(260*(e.clientY-box.top)/box.height);
  probe=x<0||x>=260||y<0||y>=260?-1:260*y+x; inspect();
};
canvas.onpointerleave=()=>{probe=-1;inspect()};
select("STAR");
</script></html>"""

if __name__ == "__main__":
    build({n:prepare(n) for n in CASES})
