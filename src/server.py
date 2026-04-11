"""
PhoneCam Pro — PC Server  (src/server.py)
==========================================
Receives phone camera frames and writes them into shared memory.
The PhoneCamDriver.dll reads from that shared memory and delivers
frames to any app (Teams, Zoom, WhatsApp, Meet) as a real webcam.

NO third-party software required. Just:
  1. Install the driver once (run installer/install.bat as Admin)
  2. Run this server
  3. Open the phone URL on your phone
  4. Pick "PhoneCam Pro Virtual Camera" in Teams/Zoom
"""

import sys, os, time, threading, socket, ctypes, struct, signal
import numpy as np
import cv2

# ── Dependency check ─────────────────────────────────────────────────────────
def check_deps():
    missing = []
    for pkg in ('flask', 'flask_socketio', 'cv2', 'numpy', 'PIL'):
        try:
            __import__(pkg)
        except ImportError:
            missing.append(pkg.replace('flask_socketio','flask-socketio')
                              .replace('cv2','opencv-python')
                              .replace('PIL','pillow'))
    if missing:
        print(f"\n[ERROR] Missing packages: {', '.join(missing)}")
        print(f"Run:  pip install {' '.join(missing)}\n")
        sys.exit(1)

check_deps()

from flask import Flask, render_template_string, request, jsonify, Response
from flask_socketio import SocketIO, emit

# ── Config ───────────────────────────────────────────────────────────────────
WIDTH          = 1280
HEIGHT         = 720
FPS            = 30
PORT           = 5000
SHARED_MEM_NAME = "PhoneCamSharedMemory"

# Shared memory layout (must match driver struct exactly):
#   4 bytes  — frame_ready (LONG)
#   4 bytes  — frame_id   (DWORD)
#   4 bytes  — width      (int)
#   4 bytes  — height     (int)
#   4 bytes  — stride     (int)
#   4 bytes  — data_size  (DWORD)
#   N bytes  — pixel data (BGR, row-major)
HEADER_SIZE  = 24
MAX_FRAME    = WIDTH * HEIGHT * 3
SHARED_SIZE  = HEADER_SIZE + MAX_FRAME

# ── Shared memory (Windows) ───────────────────────────────────────────────────
class SharedMemoryWriter:
    """
    Writes RGB frames into a Windows named shared memory segment.
    The virtual camera driver (PhoneCamDriver.dll) reads from the same segment.
    Works without any extra libraries — uses ctypes to call Win32 directly.
    """
    def __init__(self):
        self._handle = None
        self._view   = None
        self._lock   = threading.Lock()
        self._frame_id = 0
        self._active   = False

        if sys.platform == 'win32':
            self._open()

    def _open(self):
        k32 = ctypes.windll.kernel32
        # Try to create the shared memory segment
        self._handle = k32.CreateFileMappingW(
            ctypes.c_void_p(-1),  # INVALID_HANDLE_VALUE
            None,
            0x04,                  # PAGE_READWRITE
            0,
            SHARED_SIZE,
            SHARED_MEM_NAME
        )
        if not self._handle:
            err = k32.GetLastError()
            print(f"[SharedMem] CreateFileMapping failed: error {err}")
            return

        self._view = k32.MapViewOfFile(self._handle, 0xF001F, 0, 0, 0)
        if not self._view:
            print("[SharedMem] MapViewOfFile failed")
            return

        # Zero the header
        ctypes.memset(ctypes.c_void_p(self._view), 0, HEADER_SIZE)
        self._active = True
        print(f"[SharedMem] Shared memory open: '{SHARED_MEM_NAME}' ({SHARED_SIZE // 1024} KB)")

    def write_frame(self, frame_bgr: np.ndarray):
        """Write a BGR frame into shared memory."""
        if not self._active or self._view is None:
            return
        h, w = frame_bgr.shape[:2]
        stride = w * 3
        data = frame_bgr.tobytes()
        data_size = len(data)

        with self._lock:
            self._frame_id += 1
            base = self._view

            # Write header fields
            ctypes.memmove(base + 4,  struct.pack('<I', self._frame_id), 4)
            ctypes.memmove(base + 8,  struct.pack('<i', w),              4)
            ctypes.memmove(base + 12, struct.pack('<i', h),              4)
            ctypes.memmove(base + 16, struct.pack('<i', stride),         4)
            ctypes.memmove(base + 20, struct.pack('<I', data_size),      4)

            # Write pixel data
            ctypes.memmove(base + HEADER_SIZE, data, min(data_size, MAX_FRAME))

            # Set ready flag LAST (so driver doesn't read partial data)
            ctypes.memmove(base, struct.pack('<i', 1), 4)

    def close(self):
        k32 = ctypes.windll.kernel32
        if self._view:   k32.UnmapViewOfFile(self._view);    self._view = None
        if self._handle: k32.CloseHandle(self._handle);       self._handle = None
        self._active = False


# On non-Windows (Mac/Linux for dev) — stub that just logs
class SharedMemoryStub:
    def write_frame(self, frame): pass
    def close(self): pass


shared_mem = SharedMemoryWriter() if sys.platform == 'win32' else SharedMemoryStub()

# ── App state ─────────────────────────────────────────────────────────────────
app      = Flask(__name__)
app.config['SECRET_KEY'] = 'phonecam-pro-v3-secret'
socketio = SocketIO(app, cors_allowed_origins='*', async_mode='eventlet',
                    max_http_buffer_size=16 * 1024 * 1024)

latest_frame = None
frame_lock   = threading.Lock()
fps_times    = []
stats = {'fps': 0, 'resolution': '—', 'clients': 0, 'driver_active': False}

# ── Phone page HTML ───────────────────────────────────────────────────────────
PHONE_PAGE = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<title>PhoneCam Pro</title>
<script src="https://cdnjs.cloudflare.com/ajax/libs/socket.io/4.7.2/socket.io.min.js"></script>
<style>
*{box-sizing:border-box;margin:0;padding:0}
:root{--bg:#08090d;--s:#13161f;--b:#1e2334;--a:#4fffb0;--t:#d8e0f0;--m:#627099;--r:#ff4b6e}
body{background:var(--bg);color:var(--t);font-family:system-ui,sans-serif;
     min-height:100vh;display:flex;flex-direction:column;align-items:center;padding:20px 14px}
h1{font-size:22px;font-weight:800;color:var(--a);margin-bottom:3px}
.sub{font-size:12px;color:var(--m);margin-bottom:18px}
.card{background:var(--s);border:1px solid var(--b);border-radius:14px;
      padding:18px;width:100%;max-width:400px;margin-bottom:10px}
.label{font-size:9px;letter-spacing:2px;text-transform:uppercase;color:var(--a);margin-bottom:10px;display:block}
.cam{position:relative;border-radius:10px;overflow:hidden;background:#000;
     aspect-ratio:9/16;max-height:220px;margin-bottom:12px}
.cam video{width:100%;height:100%;object-fit:cover;display:block}
.cam-lbl{position:absolute;bottom:8px;left:10px;font-size:9px;
         color:rgba(79,255,176,.85);font-family:monospace;pointer-events:none}
.flip{position:absolute;bottom:8px;right:10px;width:34px;height:34px;
      background:rgba(0,0,0,.6);border:1px solid rgba(79,255,176,.3);
      border-radius:50%;display:flex;align-items:center;justify-content:center;
      cursor:pointer;font-size:15px;user-select:none}
.qrow{display:flex;gap:6px;margin-bottom:12px}
.qbtn{flex:1;padding:9px;background:#191d29;border:1px solid #252c40;
      border-radius:7px;cursor:pointer;font-size:13px;font-weight:700;color:var(--m);transition:all .15s}
.qbtn.on{background:var(--a);color:var(--bg);border-color:var(--a)}
.srow{display:flex;align-items:center;gap:8px;font-size:12px;color:var(--m);margin-bottom:12px}
.dot{width:7px;height:7px;border-radius:50%;background:var(--m)}
.dot.ok{background:var(--a)}.dot.err{background:var(--r)}
.dot.wait{background:var(--a);animation:blink 1.2s infinite}
@keyframes blink{0%,100%{opacity:1}50%{opacity:.15}}
.btn{width:100%;padding:14px;border:none;border-radius:9px;
     cursor:pointer;font-size:14px;font-weight:700;transition:all .2s}
.btn-go{background:var(--a);color:var(--bg)}
.btn-go:disabled{background:#252c40;color:var(--m);cursor:not-allowed}
.btn-stop{background:var(--r);color:#fff}
.err{background:rgba(255,75,110,.07);border:1px solid rgba(255,75,110,.2);
     border-radius:9px;padding:12px;font-size:12px;color:#ff8fa3;
     margin-bottom:10px;display:none;line-height:1.5}
.err.show{display:block}
.pills{display:flex;flex-wrap:wrap;gap:5px;margin-bottom:10px}
.pill{display:flex;align-items:center;gap:4px;padding:3px 9px;border-radius:20px;
      background:#191d29;border:1px solid #252c40;font-size:9px;color:var(--m);font-family:monospace}
.pill.ok{border-color:rgba(79,255,176,.3);color:var(--a)}
.pdot{width:4px;height:4px;border-radius:50%;background:currentColor}
</style>
</head>
<body>
<h1>📱 PhoneCam Pro</h1>
<p class="sub">Phone sender — streaming to PC virtual webcam</p>

<div class="card">
  <span class="label">Camera preview</span>
  <div class="cam">
    <video id="vid" autoplay playsinline muted></video>
    <div class="cam-lbl" id="clbl">FRONT CAM</div>
    <div class="flip" onclick="flipCam()">🔄</div>
  </div>
  <span class="label">Quality</span>
  <div class="qrow">
    <button class="qbtn"    id="q480"  onclick="setQ('480p')">480p</button>
    <button class="qbtn on" id="q720"  onclick="setQ('720p')">720p</button>
    <button class="qbtn"    id="q1080" onclick="setQ('1080p')">1080p</button>
  </div>
  <div class="err" id="err"></div>
  <div class="srow">
    <div class="dot wait" id="dot"></div>
    <span id="stxt">Connecting...</span>
  </div>
  <div class="pills" id="pills" style="display:none">
    <div class="pill" id="p-wake"><span class="pdot"></span>WAKE LOCK: –</div>
    <div class="pill ok" id="p-state"><span class="pdot"></span>READY</div>
  </div>
  <button class="btn btn-go" id="mbtn" onclick="toggle()" disabled>Start Streaming</button>
</div>

<script>
const Q={
  '480p':{w:854,h:480},
  '720p':{w:1280,h:720},
  '1080p':{w:1920,h:1080}
};
let stream=null,facing='user',quality='720p',sending=false,timer=null;
let wakeLock=null;
const canvas=document.createElement('canvas');
const ctx=canvas.getContext('2d');

const socket=io();
socket.on('connect',()=>{setS('ok','Connected to PC');document.getElementById('mbtn').disabled=false});
socket.on('disconnect',()=>{setS('err','Disconnected — refresh');stop();document.getElementById('mbtn').disabled=true});
socket.on('cmd',async d=>{
  if(d.type==='flip')await flipCam();
  if(d.type==='quality')await setQ(d.value);
});

async function openCam(){
  clearErr();
  const q=Q[quality];
  try{
    if(stream)stream.getTracks().forEach(t=>t.stop());
    stream=await navigator.mediaDevices.getUserMedia({
      video:{facingMode:facing,width:{ideal:q.w},height:{ideal:q.h},frameRate:{ideal:30}},
      audio:false
    });
    document.getElementById('vid').srcObject=stream;
  }catch(e){
    showErr(e.name==='NotAllowedError'?'Camera permission denied. Allow camera in browser address bar.':'Camera error: '+e.message);
  }
}

async function flipCam(){
  facing=facing==='user'?'environment':'user';
  document.getElementById('clbl').textContent=facing==='user'?'FRONT CAM':'BACK CAM';
  await openCam();
}

async function setQ(q){
  quality=q;
  ['480p','720p','1080p'].forEach(p=>{
    document.getElementById('q'+p.replace('p','')).className='qbtn'+(p===q?' on':'');
  });
  if(stream)await openCam();
}

function toggle(){sending?stop():start()}

function start(){
  if(!stream)return;
  sending=true;
  document.getElementById('mbtn').textContent='⏹ Stop Streaming';
  document.getElementById('mbtn').className='btn btn-stop';
  setS('ok','📹 Streaming to PC virtual webcam');
  document.getElementById('pills').style.display='flex';
  requestWakeLock();
  loop();
}

function stop(){
  sending=false;
  if(timer){clearTimeout(timer);timer=null}
  document.getElementById('mbtn').textContent='Start Streaming';
  document.getElementById('mbtn').className='btn btn-go';
  setS('ok','Stopped — connected to server');
  releaseWakeLock();
}

function loop(){
  if(!sending)return;
  sendFrame();
  timer=setTimeout(loop,1000/30);
}

function sendFrame(){
  if(!stream)return;
  const vt=stream.getVideoTracks()[0];
  if(!vt)return;
  const s=vt.getSettings();
  canvas.width=s.width||1280;
  canvas.height=s.height||720;
  const v=document.getElementById('vid');
  ctx.drawImage(v,0,0,canvas.width,canvas.height);
  canvas.toBlob(blob=>{
    if(!blob||!sending)return;
    blob.arrayBuffer().then(buf=>socket.emit('frame',{data:buf,w:canvas.width,h:canvas.height}));
  },'image/jpeg',0.82);
}

async function requestWakeLock(){
  if(!('wakeLock' in navigator)){setPill('p-wake','WAKE LOCK: N/A',false);return}
  try{
    wakeLock=await navigator.wakeLock.request('screen');
    wakeLock.addEventListener('release',()=>{wakeLock=null;setPill('p-wake','WAKE LOCK: OFF',false)});
    setPill('p-wake','WAKE LOCK: ON',true);
  }catch(e){setPill('p-wake','WAKE LOCK: BLOCKED',false)}
}

function releaseWakeLock(){if(wakeLock){wakeLock.release();wakeLock=null}}

function setPill(id,text,ok){
  const el=document.getElementById(id);
  el.className='pill'+(ok?' ok':'');
  el.innerHTML=`<span class="pdot"></span>${text}`;
}

function setS(cls,text){
  document.getElementById('dot').className='dot '+cls;
  document.getElementById('stxt').textContent=text;
}
function showErr(m){const e=document.getElementById('err');e.textContent=m;e.classList.add('show')}
function clearErr(){document.getElementById('err').classList.remove('show')}

window.addEventListener('DOMContentLoaded',()=>openCam());
document.addEventListener('visibilitychange',async()=>{
  if(document.visibilityState==='visible'&&sending&&!wakeLock)await requestWakeLock();
});
</script>
</body>
</html>"""

# ── PC Dashboard HTML ─────────────────────────────────────────────────────────
PC_DASHBOARD = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PhoneCam Pro</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
:root{--bg:#08090d;--s:#13161f;--s2:#191d29;--b:#1e2334;--b2:#252c40;
      --a:#4fffb0;--t:#d8e0f0;--m:#627099;--r:#ff4b6e;--am:#ffbc4b}
body{background:var(--bg);color:var(--t);font-family:system-ui,sans-serif;
     min-height:100vh;padding:22px 16px}
/* Grid bg */
body::before{content:'';position:fixed;inset:0;z-index:0;
  background-image:linear-gradient(rgba(79,255,176,.016) 1px,transparent 1px),
    linear-gradient(90deg,rgba(79,255,176,.016) 1px,transparent 1px);
  background-size:52px 52px;pointer-events:none}
.wrap{position:relative;z-index:1;max-width:900px;margin:0 auto}
.hdr{text-align:center;margin-bottom:22px}
.hdr h1{font-size:30px;font-weight:800;color:var(--a);letter-spacing:-0.5px}
.hdr p{font-size:12px;color:var(--m);margin-top:3px}
.grid{display:grid;grid-template-columns:1fr 340px;gap:12px}
@media(max-width:720px){.grid{grid-template-columns:1fr}}
.card{background:var(--s);border:1px solid var(--b);border-radius:16px;padding:20px;position:relative;overflow:hidden}
.card::before{content:'';position:absolute;top:0;left:0;right:0;height:1px;
  background:linear-gradient(90deg,transparent,rgba(79,255,176,.18),transparent)}
.lbl{font-size:9px;letter-spacing:2.5px;text-transform:uppercase;color:var(--a);margin-bottom:12px;display:block}
/* Video */
.vid{position:relative;border-radius:10px;overflow:hidden;background:#000;aspect-ratio:16/9;margin-bottom:12px}
.vid img,.vid video{width:100%;height:100%;object-fit:cover;display:block}
.ph{position:absolute;inset:0;display:flex;flex-direction:column;
    align-items:center;justify-content:center;gap:8px;color:var(--m);font-size:12px;text-align:center}
.ph-ico{font-size:34px;opacity:.28}
/* Brackets */
.vid::before,.vid::after,.vbr,.vbl{content:'';position:absolute;width:16px;height:16px;
  border-color:var(--a);border-style:solid;z-index:4;pointer-events:none;opacity:.55}
.vid::before{top:8px;left:8px;border-width:2px 0 0 2px}
.vid::after{top:8px;right:8px;border-width:2px 2px 0 0}
.vbr{bottom:8px;right:8px;border-width:0 2px 2px 0;position:absolute}
.vbl{bottom:8px;left:8px;border-width:0 0 2px 2px;position:absolute}
/* Stats bar */
.shud{position:absolute;top:0;left:0;right:0;padding:7px 12px;
      background:linear-gradient(rgba(0,0,0,.8),transparent);
      display:none;align-items:center;gap:10px;z-index:3}
.stat{font-family:monospace;font-size:10px;color:rgba(79,255,176,.85)}
.live{margin-left:auto;background:var(--r);color:#fff;font-family:monospace;
      font-size:9px;letter-spacing:1px;padding:3px 8px;border-radius:20px;
      display:flex;align-items:center;gap:4px}
.ldot{width:4px;height:4px;background:#fff;border-radius:50%;animation:blink .9s infinite}
@keyframes blink{0%,100%{opacity:1}50%{opacity:.15}}
/* Stat cards */
.scards{display:flex;gap:8px;margin-bottom:12px}
.sc{flex:1;background:#0e1018;border:1px solid var(--b2);border-radius:8px;padding:10px;text-align:center}
.sv{font-size:17px;font-weight:700;color:var(--a);font-family:monospace}
.sk{font-size:9px;color:var(--m);margin-top:2px;letter-spacing:1px;text-transform:uppercase}
/* Status */
.srow{display:flex;align-items:center;gap:7px;font-size:12px;color:var(--m)}
.dot{width:7px;height:7px;border-radius:50%;background:var(--m)}
.dot.ok{background:var(--a)}.dot.wait{background:var(--a);animation:blink 1.3s infinite}
.dot.err{background:var(--r)}.dot.warn{background:var(--am)}
/* Controls */
.cgrid{display:grid;grid-template-columns:1fr 1fr;gap:6px;margin-bottom:12px}
.ctrl{padding:9px 6px;background:var(--s2);border:1px solid var(--b2);border-radius:7px;
      cursor:pointer;font-size:11px;color:var(--m);transition:all .15s;font-family:monospace;text-align:center}
.ctrl:hover{border-color:var(--a);color:var(--a);background:rgba(79,255,176,.05)}
.ctrl:disabled{opacity:.28;cursor:not-allowed;pointer-events:none}
/* Quality */
.qrow{display:flex;gap:6px;margin-bottom:12px}
.qbtn{flex:1;padding:8px;background:var(--s2);border:1px solid var(--b2);
      border-radius:7px;cursor:pointer;font-size:12px;font-weight:700;
      color:var(--m);transition:all .15s}
.qbtn:hover{border-color:var(--a);color:var(--a)}
.qbtn.on{background:var(--a);color:var(--bg);border-color:var(--a)}
.qbtn:disabled{opacity:.28;cursor:not-allowed;pointer-events:none}
/* Driver status */
.driver-box{background:rgba(79,255,176,.05);border:1px solid rgba(79,255,176,.12);
            border-radius:9px;padding:12px 14px;font-size:11.5px;color:var(--m);
            line-height:1.65;margin-bottom:10px}
.driver-box.warn{background:rgba(255,188,75,.05);border-color:rgba(255,188,75,.15)}
.driver-box b{color:var(--a)}
.driver-box.warn b{color:var(--am)}
.driver-box code{background:#0e1018;border:1px solid var(--b2);border-radius:4px;
                 padding:1px 5px;font-size:10.5px;color:var(--a);font-family:monospace}
/* Phone URL */
.purl{font-family:monospace;font-size:13px;color:var(--a);background:#0e1018;
      border:1px solid var(--b2);border-radius:8px;padding:10px 13px;
      margin-bottom:10px;word-break:break-all;cursor:pointer}
.purl:hover{border-color:var(--a)}
.divider{height:1px;background:var(--b);margin:12px 0}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <h1>📡 PhoneCam Pro</h1>
    <p>PC Dashboard — phone camera → virtual webcam → Teams / Zoom / WhatsApp</p>
  </div>

  <div class="grid">
    <!-- Left: video -->
    <div>
      <div class="card">
        <span class="lbl">Live stream</span>
        <div class="vid" id="vid-wrap">
          <div class="vbr"></div><div class="vbl"></div>
          <div class="shud" id="shud">
            <span class="stat" id="s-fps">—</span>
            <span class="stat" id="s-res">—</span>
            <span class="stat" id="s-kbps">—</span>
            <div class="live"><div class="ldot"></div>LIVE</div>
          </div>
          <div class="ph" id="ph">
            <div class="ph-ico">📷</div>
            <span>Waiting for phone...<br><small style="opacity:.5">open the phone URL below on your phone</small></span>
          </div>
          <img id="preview" style="display:none" alt="stream">
        </div>
        <div class="scards">
          <div class="sc"><div class="sv" id="v-fps">—</div><div class="sk">FPS</div></div>
          <div class="sc"><div class="sv" id="v-res">—</div><div class="sk">Resolution</div></div>
          <div class="sc"><div class="sv" id="v-ph">0</div><div class="sk">Phones</div></div>
        </div>
        <div class="srow">
          <div class="dot wait" id="dot"></div>
          <span id="stxt">Waiting for phone to connect...</span>
        </div>
      </div>
    </div>

    <!-- Right: controls -->
    <div>
      <div class="card" style="margin-bottom:12px">
        <span class="lbl">Camera controls</span>
        <div class="cgrid">
          <button class="ctrl" id="b-flip"   onclick="cmd('flip')"          disabled>↺ Flip Camera</button>
          <button class="ctrl" id="b-mirror" onclick="toggleMirror()"       disabled>🪞 Mirror</button>
          <button class="ctrl" id="b-snap"   onclick="snapshot()"           disabled>📸 Snapshot</button>
          <button class="ctrl" id="b-fs"     onclick="fullscreen()"         disabled>⛶ Fullscreen</button>
        </div>
        <span class="lbl">Phone camera quality</span>
        <div class="qrow">
          <button class="qbtn"    id="q480"  onclick="setQ('480p')"  disabled>480p</button>
          <button class="qbtn on" id="q720"  onclick="setQ('720p')"  disabled>720p</button>
          <button class="qbtn"    id="q1080" onclick="setQ('1080p')" disabled>1080p</button>
        </div>
        <div class="divider"></div>
        <div class="srow" style="margin-bottom:0">
          <div class="dot" id="drv-dot"></div>
          <span id="drv-txt" style="font-size:11px">Virtual camera: checking...</span>
        </div>
      </div>

      <div class="card">
        <span class="lbl">📱 Open on your phone</span>
        <div class="purl" id="purl" onclick="copyURL(this)" title="Click to copy">
          Loading...
        </div>
        <div style="font-size:10.5px;color:var(--m);margin-bottom:12px">
          Click to copy · Same WiFi network required
        </div>
        <div class="driver-box" id="drv-box">
          <b>Virtual camera status loading...</b>
        </div>
      </div>
    </div>
  </div>
</div>

<script>
let mirrored=false, connected=false, pollTimer=null;

async function fetchFrame(){
  try{
    const r=await fetch('/frame?t='+Date.now());
    if(!r.ok)return;
    const blob=await r.blob();
    const img=document.getElementById('preview');
    const old=img.src;
    img.src=URL.createObjectURL(blob);
    img.style.display='block';
    img.style.transform=mirrored?'scaleX(-1)':'';
    document.getElementById('ph').style.display='none';
    document.getElementById('shud').style.display='flex';
    if(old&&old.startsWith('blob:'))URL.revokeObjectURL(old);
  }catch(e){}
}

async function fetchStats(){
  try{
    const d=await (await fetch('/stats')).json();
    document.getElementById('v-fps').textContent=d.fps||'—';
    document.getElementById('v-res').textContent=d.resolution||'—';
    document.getElementById('v-ph').textContent=d.clients||0;
    document.getElementById('purl').textContent=d.phone_url||'...';

    // Driver status
    const db=document.getElementById('drv-box');
    const dd=document.getElementById('drv-dot');
    const dt=document.getElementById('drv-txt');
    if(d.driver_active){
      dd.className='dot ok';
      dt.textContent='Virtual camera active ✅';
      db.className='driver-box';
      db.innerHTML=`<b>PhoneCam Pro Virtual Camera is active.</b><br>
        In Teams → Settings → Devices → Camera → select <b>"PhoneCam Pro Virtual Camera"</b>.<br>
        Works in Zoom, WhatsApp, Meet, and every other app.`;
    } else {
      dd.className='dot warn';
      dt.textContent='Driver not installed';
      db.className='driver-box warn';
      db.innerHTML=`<b>⚠️ Virtual camera driver not installed.</b><br>
        Run <code>installer\\install.bat</code> as Administrator once to install the driver.<br>
        Then restart this server. No third-party software needed.`;
    }

    if(d.clients>0&&!connected){
      connected=true;
      setStatus('ok','📹 Phone connected — streaming to virtual webcam');
      enableCtrls(true);
    }else if(d.clients===0&&connected){
      connected=false;
      setStatus('wait','Waiting for phone to connect...');
      enableCtrls(false);
      document.getElementById('ph').style.display='flex';
      document.getElementById('shud').style.display='none';
    }
  }catch(e){}
}

function setStatus(cls,text){
  document.getElementById('dot').className='dot '+cls;
  document.getElementById('stxt').textContent=text;
}

function enableCtrls(on){
  ['b-flip','b-mirror','b-snap','b-fs','q480','q720','q1080']
    .forEach(id=>document.getElementById(id).disabled=!on);
}

async function cmd(type){await fetch('/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({type})})}
async function setQ(q){
  ['480p','720p','1080p'].forEach(p=>{
    document.getElementById('q'+p.replace('p','')).className='qbtn'+(p===q?' on':'');
  });
  await fetch('/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({type:'quality',value:q})});
}

function toggleMirror(){
  mirrored=!mirrored;
  document.getElementById('b-mirror').className='ctrl'+(mirrored?' on':'');
}

function snapshot(){
  const img=document.getElementById('preview');
  const a=document.createElement('a');
  a.href=img.src;a.download='phonecam_'+Date.now()+'.jpg';a.click();
}

function fullscreen(){
  const el=document.getElementById('vid-wrap');
  document.fullscreenElement?document.exitFullscreen():el.requestFullscreen?.();
}

function copyURL(el){
  navigator.clipboard?.writeText(el.textContent.trim()).then(()=>{
    const old=el.textContent;
    el.textContent='✓ Copied!';
    setTimeout(()=>el.textContent=old,2000);
  });
}

// Poll
setInterval(fetchFrame,34);   // ~30fps preview
setInterval(fetchStats,1000);
fetchStats();
</script>
</body>
</html>"""

# ── Socket.IO events ──────────────────────────────────────────────────────────
@socketio.on('connect')
def on_connect():
    stats['clients'] += 1
    print(f"[+] Phone connected  (total: {stats['clients']})")

@socketio.on('disconnect')
def on_disconnect():
    stats['clients'] = max(0, stats['clients'] - 1)
    print(f"[-] Phone disconnected  (total: {stats['clients']})")

@socketio.on('frame')
def on_frame(data):
    global latest_frame
    raw = data.get('data')
    if raw is None:
        return
    try:
        jpg   = bytes(raw) if not isinstance(raw, (bytes, bytearray)) else raw
        arr   = np.frombuffer(jpg, dtype=np.uint8)
        frame = cv2.imdecode(arr, cv2.IMREAD_COLOR)
        if frame is None:
            return

        # Resize to target
        resized = cv2.resize(frame, (WIDTH, HEIGHT), interpolation=cv2.INTER_LINEAR)

        with frame_lock:
            latest_frame = resized

        # Write to shared memory → driver reads this
        shared_mem.write_frame(resized)

        # Stats
        now = time.time()
        fps_times.append(now)
        while fps_times and fps_times[0] < now - 2:
            fps_times.pop(0)
        stats['fps']        = len(fps_times) // 2
        stats['resolution'] = f"{data.get('w','?')}×{data.get('h','?')}"

    except Exception as e:
        print(f"[frame error] {e}")

# ── Routes ────────────────────────────────────────────────────────────────────
@app.route('/')
def index(): return PC_DASHBOARD

@app.route('/phone')
def phone(): return PHONE_PAGE

@app.route('/frame')
def get_frame():
    with frame_lock:
        if latest_frame is None:
            return Response(status=204)
        frame = latest_frame.copy()
    _, buf = cv2.imencode('.jpg', frame, [cv2.IMWRITE_JPEG_QUALITY, 86])
    return Response(buf.tobytes(), mimetype='image/jpeg',
                    headers={'Cache-Control': 'no-store'})

@app.route('/stats')
def get_stats():
    # Check if driver is installed by looking for the registry key
    driver_active = False
    if sys.platform == 'win32':
        try:
            import winreg
            key = winreg.OpenKey(winreg.HKEY_CLASSES_ROOT,
                r"CLSID\{A5A3A3A3-0000-0000-C000-000000000046}")
            winreg.CloseKey(key)
            driver_active = True
        except Exception:
            driver_active = False

    return jsonify({
        'fps':          stats['fps'],
        'resolution':   stats['resolution'],
        'clients':      stats['clients'],
        'driver_active': driver_active,
        'phone_url':    f"http://{get_local_ip()}:{PORT}/phone"
    })

@app.route('/cmd', methods=['POST'])
def send_cmd():
    socketio.emit('cmd', request.json)
    return jsonify({'ok': True})

# ── Helpers ───────────────────────────────────────────────────────────────────
def get_local_ip():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]; s.close()
        return ip
    except Exception:
        return "127.0.0.1"

def on_exit(*_):
    shared_mem.close()
    sys.exit(0)

signal.signal(signal.SIGINT, on_exit)
signal.signal(signal.SIGTERM, on_exit)

# ── Main ──────────────────────────────────────────────────────────────────────
if __name__ == '__main__':
    ip = get_local_ip()
    print("=" * 62)
    print("  PhoneCam Pro — PC Server")
    print("=" * 62)
    print(f"\n  PC Dashboard : http://localhost:{PORT}")
    print(f"  Phone URL    : http://{ip}:{PORT}/phone")
    print(f"\n  Open the Phone URL in your phone browser.")
    print(f"  Both devices must be on the same WiFi network.")

    if sys.platform == 'win32':
        try:
            import winreg
            winreg.OpenKey(winreg.HKEY_CLASSES_ROOT,
                r"CLSID\{A5A3A3A3-0000-0000-C000-000000000046}")
            print(f"\n  Virtual camera : PhoneCam Pro Virtual Camera ✅")
            print(f"  → Select it in Teams / Zoom / WhatsApp settings")
        except Exception:
            print(f"\n  Virtual camera : ⚠️  Driver not installed")
            print(f"  → Run installer\\install.bat as Administrator")
    print("=" * 62 + "\n")

    socketio.run(app, host='0.0.0.0', port=PORT, debug=False)
