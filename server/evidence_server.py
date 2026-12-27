#!/usr/bin/env python3
"""Server nội bộ nhận ảnh người phớt lờ cảnh báo từ board, có trang web cho người quản lý duyệt.
Chỉ dùng thư viện chuẩn. Ảnh là dữ liệu cá nhân: chỉ lắng nghe trong mạng nội bộ và tự xóa sau --keep-days ngày.

    python3 server/evidence_server.py [--host 10.42.0.1] [--port 5000] [--keep-days 7]
"""
import argparse
import json
import re
import sqlite3
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent
DATA = ROOT / "data"
MAX_JPEG = 2 * 1024 * 1024
db_lock = threading.Lock()


def open_db():
    (DATA / "img").mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(DATA / "evidence.db", check_same_thread=False)
    db.execute("""CREATE TABLE IF NOT EXISTS evidence (
        id INTEGER PRIMARY KEY AUTOINCREMENT, t REAL, device TEXT, track INTEGER,
        no_helmet INTEGER, no_vest INTEGER, score REAL, bytes INTEGER, review TEXT DEFAULT 'pending')""")
    db.commit()
    return db


def clear_all(db):
    """Xóa toàn bộ bằng chứng và kết quả duyệt, kể cả ảnh mồ côi. Không khôi phục được."""
    with db_lock:
        n = db.execute("DELETE FROM evidence").rowcount
        db.commit()
        for f in (DATA / "img").glob("*.jpg"):
            f.unlink(missing_ok=True)
    print(f"người quản lý đã xóa toàn bộ dữ liệu ({n} ảnh)", flush=True)
    return n


def purge(db, keep_days):
    limit = time.time() - keep_days * 86400
    with db_lock:
        rows = db.execute("SELECT id FROM evidence WHERE t < ?", (limit,)).fetchall()
        for (i,) in rows:
            (DATA / "img" / f"{i}.jpg").unlink(missing_ok=True)
        db.execute("DELETE FROM evidence WHERE t < ?", (limit,))
        db.commit()
    if rows:
        print(f"đã xóa {len(rows)} ảnh quá hạn", flush=True)


class Handler(BaseHTTPRequestHandler):
    server_version = "PPEEvidence/1.0"

    def log_message(self, fmt, *args):
        pass

    def reply(self, code, body=b"", ctype="text/plain; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        db = self.server.db
        m = re.fullmatch(r"/api/review/(\d+)/(confirmed|rejected|pending)", self.path)
        if m:
            with db_lock:
                db.execute("UPDATE evidence SET review=? WHERE id=?", (m[2], int(m[1])))
                db.commit()
            return self.reply(200, b"ok")
        if self.path == "/api/clear":
            # Header riêng buộc trình duyệt kiểm tra CORS, trang web lạ không tự gọi được
            if self.headers.get("X-PPE-Clear") != "all":
                return self.reply(403)
            return self.reply(200, json.dumps({"deleted": clear_all(db)}).encode(), "application/json")
        if self.path != "/api/evidence":
            return self.reply(404)
        n = int(self.headers.get("Content-Length", 0))
        if n <= 0 or n > MAX_JPEG:
            return self.reply(413)
        jpeg = self.rfile.read(n)
        if len(jpeg) != n or jpeg[:2] != b"\xff\xd8":
            return self.reply(400, b"not a jpeg")
        h = self.headers
        device = re.sub(r"[^\w.-]", "", h.get("X-PPE-Device", "?"))[:32]
        t = time.time() - max(0.0, float(h.get("X-PPE-Age", 0)))  # đồng hồ board không tin được, tính từ lúc nhận
        with db_lock:
            cur = db.execute(
                "INSERT INTO evidence (t, device, track, no_helmet, no_vest, score, bytes) VALUES (?,?,?,?,?,?,?)",
                (t, device, int(h.get("X-PPE-Track", 0)), int(h.get("X-PPE-No-Helmet", 0)),
                 int(h.get("X-PPE-No-Vest", 0)), float(h.get("X-PPE-Score", 0)), n))
            db.commit()
            (DATA / "img" / f"{cur.lastrowid}.jpg").write_bytes(jpeg)
        print(f"nhận ảnh #{cur.lastrowid} từ {device}: người {h.get('X-PPE-Track')}, {n / 1024:.1f} KB", flush=True)
        self.reply(200, b"ok")

    def do_GET(self):
        db = self.server.db
        if self.path == "/":
            return self.reply(200, PAGE.encode(), "text/html; charset=utf-8")
        if self.path == "/api/list":
            with db_lock:
                rows = db.execute("SELECT id,t,device,track,no_helmet,no_vest,score,bytes,review FROM evidence "
                                  "ORDER BY id DESC LIMIT 200").fetchall()
            keys = "id t device track no_helmet no_vest score bytes review".split()
            return self.reply(200, json.dumps([dict(zip(keys, r)) for r in rows]).encode(), "application/json")
        m = re.fullmatch(r"/img/(\d+)\.jpg", self.path)
        if m:
            f = DATA / "img" / f"{int(m[1])}.jpg"
            if f.exists():
                return self.reply(200, f.read_bytes(), "image/jpeg")
        self.reply(404)


PAGE = """<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>Bằng chứng PPE</title>
<style>
:root{color-scheme:light;--s0:#f4f3f0;--s1:#fcfcfb;--b:#e3e2de;--t:#0b0b0b;--t2:#52514e;--good:#0ca30c;--crit:#d03b3b}
@media(prefers-color-scheme:dark){:root{color-scheme:dark;--s0:#121211;--s1:#1a1a19;--b:#2e2e2c;--t:#f0efec;--t2:#c3c2b7}}
*{box-sizing:border-box}body{margin:0;background:var(--s0);color:var(--t);font:14px/1.4 system-ui,sans-serif}
header{padding:14px 16px;background:var(--s1);border-bottom:1px solid var(--b);display:flex;gap:12px;
align-items:center;justify-content:space-between}h1{font-size:18px;margin:0}
.sub{color:var(--t2);font-size:13px}main{padding:16px;display:grid;gap:14px;
grid-template-columns:repeat(auto-fill,minmax(210px,1fr));max-width:1400px;margin:0 auto}
.card{background:var(--s1);border:1px solid var(--b);border-radius:10px;overflow:hidden}
.card img{width:100%;aspect-ratio:2/3;object-fit:cover;display:block;background:#000}
.info{padding:10px 12px}.type{font-weight:650}.meta{color:var(--t2);font-size:12.5px}
.btns{display:flex;gap:6px;margin-top:8px}button{flex:1;font:inherit;font-size:13px;padding:5px;cursor:pointer;
border-radius:6px;border:1px solid var(--b);background:none;color:var(--t)}
#clear{flex:none;padding:7px 12px;color:var(--crit);border-color:var(--crit)}
#clear:disabled{color:var(--t2);border-color:var(--b);cursor:default}
.confirmed{outline:2px solid var(--crit)}.rejected{opacity:.5}
.state{font-size:12.5px;margin-top:8px;font-weight:600}.empty{color:var(--t2);padding:24px}
</style></head><body><header><div><h1>Người phớt lờ cảnh báo</h1>
<div class="sub" id="sub">Đang tải…</div></div><button id="clear" disabled>Xóa toàn bộ dữ liệu</button></header>
<main id="list"></main>
<script>
const LABEL={confirmed:'Đã xác nhận vi phạm',rejected:'Đã đánh dấu nhận nhầm'};
async function review(id,s){await fetch(`/api/review/${id}/${s}`,{method:'POST'});load();}
async function clearAll(){
  const l=JSON.parse(last||'[]'),n=l.filter(e=>e.review==='confirmed').length;
  if(!confirm(`Xóa toàn bộ ảnh và kết quả duyệt trên server?\n\nĐang hiển thị ${l.length} ảnh, trong đó ${n} ảnh đã xác nhận vi phạm. Không thể khôi phục.`))return;
  const b=document.getElementById('clear');b.disabled=true;
  try{const r=await fetch('/api/clear',{method:'POST',headers:{'X-PPE-Clear':'all'}});
    if(!r.ok)throw 0;await load();
  }catch(e){b.disabled=false;alert('Không xóa được, dữ liệu vẫn còn. Hãy kiểm tra server rồi thử lại.');}
}
document.getElementById('clear').onclick=clearAll;
function card(e){
  const c=document.createElement('div');c.className='card '+e.review;
  const img=new Image();img.src=`/img/${e.id}.jpg`;img.alt='Ảnh người vi phạm số '+e.id;c.append(img);
  const i=document.createElement('div');i.className='info';
  const ty=document.createElement('div');ty.className='type';
  ty.textContent=[e.no_helmet&&'Không mũ',e.no_vest&&'Không áo'].filter(Boolean).join(' · ')||'Vi phạm';
  const m=document.createElement('div');m.className='meta';
  m.textContent=`${new Date(e.t*1000).toLocaleString('vi-VN')} · ${e.device} · độ tin cậy ${e.score.toFixed(2)} · ${(e.bytes/1024).toFixed(0)} KB`;
  i.append(ty,m);
  if(e.review==='pending'){
    const b=document.createElement('div');b.className='btns';
    [['confirmed','Xác nhận'],['rejected','Nhận nhầm']].forEach(([s,t])=>{
      const x=document.createElement('button');x.textContent=t;x.onclick=()=>review(e.id,s);b.append(x);});
    i.append(b);
  }else{const s=document.createElement('div');s.className='state';s.textContent=LABEL[e.review];i.append(s);}
  c.append(i);return c;
}
let last='';
async function load(){
  try{const r=await fetch('/api/list');const t=await r.text();
    if(t!==last){last=t;const l=JSON.parse(t),box=document.getElementById('list');box.replaceChildren();
      if(l.length)l.forEach(e=>box.append(card(e)));
      else{const d=document.createElement('div');d.className='empty';d.textContent='Chưa có ảnh nào.';box.append(d);}
      document.getElementById('sub').textContent=`${l.length} ảnh · ${l.filter(e=>e.review==='pending').length} chờ duyệt`;
      document.getElementById('clear').disabled=!l.length;}
  }catch(e){document.getElementById('sub').textContent='Mất kết nối server';}
}
load();setInterval(load,3000);
</script></body></html>"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="10.42.0.1", help="địa chỉ cổng LAN nối với board; không dùng 0.0.0.0")
    ap.add_argument("--port", type=int, default=5000)
    ap.add_argument("--keep-days", type=float, default=7)
    a = ap.parse_args()
    db = open_db()
    purge(db, a.keep_days)
    srv = ThreadingHTTPServer((a.host, a.port), Handler)
    srv.db = db

    def cleaner():
        while True:
            time.sleep(3600)
            purge(db, a.keep_days)

    threading.Thread(target=cleaner, daemon=True).start()
    print(f"server bằng chứng: http://{a.host}:{a.port}  (dữ liệu: {DATA}, tự xóa sau {a.keep_days} ngày)", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
