"""Package the workshop for offline use. Usage: python3 tools/package_dog_audio.py OUTPUT_DIR

Run after render_wooden_dog_audio.py has generated stills and the 216-frame clip.
The portable HTML uses the same inline script as the main guide. The optional
captioned handout needs ffmpeg built with libass and a CJK font.
"""
import argparse
import base64
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LAB = ROOT / 'docs/lab'
NAME = 'wooden-dog-audio'


def video(out):
    lines = [
        ('认清这套零件', '先断电。只有预装了收音和播放功能的套件才接喇叭。'),
        ('安装两块板和喇叭', '板下垫绝缘柱，露出收音孔。只固定喇叭外圈。'),
        ('收音线  /  MIC', 'IO42 — CLK      IO14 — DATA      GND — GND'),
        ('播放线  /  SPK', 'IO41 — BCLK     IO1 — LRCLK     GPIO38 — SDA（必接）'),
        ('接电源线与喇叭插头', '断电。S3 的 5V 接 VCC，GND 接 GND。喇叭插白色两针口，两线都不接地。'),
        ('请大人检查后通电', '说「小白小白」，听有没有回答「我在」。啸叫、发热或重启就断电。'),
    ]
    header = '''[Script Info]
ScriptType: v4.00+
PlayResX: 960
PlayResY: 648
WrapStyle: 2
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Head,PingFang SC,29,&H00A3DDF6,&H00FFFFFF,&H00000000,&H00000000,-1,0,0,0,100,100,0,0,1,0,0,7,26,12,553,1
Style: Body,PingFang SC,23,&H00F6FAFA,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,7,26,12,596,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
'''
    for i, (name, body) in enumerate(lines):
        start = f'0:00:{3*i:02d}.00'
        end = f'0:00:{3*i+3:02d}.00'
        header += f'Dialogue: 0,{start},{end},Head,,0,0,0,,{i+1:02d}   {name}\n'
        header += f'Dialogue: 0,{start},{end},Body,,0,0,0,,{body}\n'
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / 'steps.ass').write_text(header,encoding='utf-8')
        subprocess.run(['ffmpeg','-nostdin','-y','-loglevel','error','-threads','2','-filter_threads','2','-i',str(LAB/f'{NAME}.mp4'),
                        '-vf','pad=960:648:0:0:0x183d35,ass=steps.ass','-c:v','libx264','-threads','2','-crf','16',
                        '-pix_fmt','yuv420p','-movflags','+faststart',str(out/'小木狗-音频版安装.mp4')],cwd=tmp,check=True)


def portable(out):
    page=(LAB/'wooden-crawler-build.html').read_text(encoding='utf-8')
    # Use the same file directly offline, including the three guide modes and wiring diagrams.
    page=page.replace('function loadMode(){mode(',"function loadMode(){if(!location.hash){mode(false,true);return}mode(")
    assets={}
    def embed(match):
        attr,source=match.groups()
        f=(LAB/source).resolve()
        if not f.is_relative_to(ROOT) or not f.is_file():raise ValueError(source)
        assets[f.name]=f
        return f'data-{attr}="{f.name}"'
    page=re.sub(r'(href|src|poster)="([^"#]+)"',embed,page)
    parts=[]
    for name,path in assets.items():
        mime={'.svg':'image/svg+xml','.png':'image/png','.mp4':'video/mp4','.md':'text/plain;charset=utf-8',
              '.blend':'application/octet-stream','.py':'text/plain;charset=utf-8'}[path.suffix]
        parts.append(f'"{name}":["{mime}","{base64.b64encode(path.read_bytes()).decode()}"]')
    js='''<script>(()=>{
    const files={''' + ','.join(parts) + '''};
    const urls={};
    for(const key of ['src','poster','href'])for(const el of document.querySelectorAll('[data-'+key+']')){
      const name=el.dataset[key], [mime,b64]=files[name];
      if(!urls[name]){
        const data=Uint8Array.from(atob(b64), char=>char.charCodeAt(0));
        urls[name]=URL.createObjectURL(new Blob([data],{type:mime}));
      }
      el.setAttribute(key,urls[name]);
      if(key==='href'){if(name.endsWith('.blend')||name.endsWith('.py'))el.download=name;else el.target='_blank'}
    }
    })();</script>'''
    page=page.replace('<script>',js+'<script>',1)
    (out/'小木狗-音频版安装.html').write_text(page,encoding='utf-8')


def bundle(out):
    with zipfile.ZipFile(out/'小木狗-全套现场手册.zip','w',zipfile.ZIP_DEFLATED) as z:
        for name in ('wooden-crawler-build.md','wooden-crawler-build.html','wooden-crawler-wiring.md',
                     'wooden-crawler-wiring.html','wooden-crawler-wiring.svg','wooden-crawler-wiring-kids.svg',
                     'wooden-dog-realistic.blend','wooden-dog-realistic-hero.png','wooden-dog-audio.blend',
                     'wooden-dog-power-wiring.svg','wooden-dog-audio-wiring.svg','wooden-dog-audio.png','wooden-dog-audio-detail.png','wooden-dog-audio.mp4'):
            z.write(LAB/name,'docs/lab/'+name)
        for name in ('render_wooden_dog_scene.py','render_wooden_dog_audio.py','package_dog_audio.py'):
            z.write(ROOT/'tools'/name,'tools/'+name)
        z.writestr('打开音频版.html','<!doctype html><meta charset="utf-8"><meta http-equiv="refresh" content="0;url=docs/lab/wooden-crawler-build.html#audio"><a href="docs/lab/wooden-crawler-build.html#audio">音频版六步安装</a>')
        if (out/'小木狗-音频版安装.mp4').exists():z.write(out/'小木狗-音频版安装.mp4','小木狗-音频版安装.mp4')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path)
    parser.add_argument('--no-captions',action='store_true')
    args=parser.parse_args(); dest=args.output.resolve();dest.mkdir(parents=True,exist_ok=True)
    if not args.no_captions:video(dest)
    portable(dest);bundle(dest)
