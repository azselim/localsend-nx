#include <algorithm>
#include <cstdio>
#include <ctime>

#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "net.hpp"
#include "title_lookup.hpp"
#include "tls.hpp"
#include "util.hpp"

namespace ls {

// One page for browsers: downloads what is shared, or sends files to this device through the upload API.
static const char* kWebPage = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>LocalSend NX</title>
<style>
*{box-sizing:border-box}
body{margin:0;min-height:100vh;background:#0e1514;color:#e2eae8;font:15px/1.4 system-ui,-apple-system,sans-serif;
display:flex;flex-direction:column;align-items:center}
main{width:100%;max-width:500px;padding:40px 20px 24px;flex:1}
header{display:flex;align-items:center;gap:14px;margin-bottom:28px}
header img{width:44px;height:44px}
h1{font-size:22px;margin:0;font-weight:650;word-break:break-word}
.dim{color:#9dadaa}.faint{color:#667774;font-size:13px}.err{color:#ff8e85}
.card{background:#162120;border:1px solid #1f2c2a;border-radius:20px;padding:8px 20px 20px}
.drop{display:block;cursor:pointer;border:2px dashed #2b3d3a;border-radius:16px;padding:44px 20px;text-align:center;margin-top:12px;transition:.15s}
.drop.over{border-color:#4fd1bf;background:#1a2e2b}
.drop svg{width:44px;height:44px;color:#4fd1bf;margin-bottom:10px}
.drop h2{font-size:18px;margin:0 0 4px;font-weight:600}
.head{display:flex;justify-content:space-between;align-items:center;gap:12px;padding:10px 0 6px}
.head b{font-size:15px;font-weight:600}
.link{color:#9dadaa;font:500 14px system-ui,sans-serif;cursor:pointer;background:none;border:0;padding:0}
.row{display:flex;align-items:center;gap:14px;padding:11px 0}
.ext,.art{width:48px;height:48px;border-radius:12px;flex:none}
.art{object-fit:cover;background:#1f2e2b}
.ext{background:#1f2e2b;color:#4fd1bf;font:700 11px system-ui,sans-serif;display:flex;align-items:center;
justify-content:center;text-transform:uppercase}
.info{flex:1;min-width:0}
.title{font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.x{width:32px;height:32px;border-radius:50%;border:0;background:none;color:#667774;cursor:pointer;flex:none;
display:flex;align-items:center;justify-content:center}
.x:hover{background:#1f2e2b;color:#e2eae8}.x svg{width:16px;height:16px}
.add{display:flex;align-items:center;gap:14px;color:#9dadaa;font-size:14px;padding:10px 0 2px;cursor:pointer}
.add span{width:48px;text-align:center;color:#4fd1bf;font-size:22px;line-height:1}
.btn{display:block;width:100%;text-align:center;background:#4fd1bf;color:#00201c;border:0;border-radius:999px;
padding:13px 22px;font:600 15px system-ui,sans-serif;margin-top:18px;cursor:pointer;text-decoration:none}
.btn.inline{display:inline-block;width:auto;margin-top:18px}
.btn.ghost{background:transparent;color:#4fd1bf;box-shadow:inset 0 0 0 1.5px #2f4c47}
.bar{height:4px;background:#22302e;border-radius:2px;margin-top:7px;overflow:hidden}
.bar i{display:block;height:100%;width:0;background:#4fd1bf;transition:width .2s}
.ok{color:#4fd1bf;font-weight:600;font-size:13px;flex:none}
.icon{width:38px;height:38px;border-radius:50%;background:#1f2e2b;display:flex;align-items:center;justify-content:center;
color:#4fd1bf;flex:none}
.icon svg{width:18px;height:18px}
input[type=file]{display:none}
.where{border-top:1px solid #1f2c2a;margin-top:10px;padding-top:16px}
.where .faint{margin-bottom:8px}
.seg{display:flex;background:#0f1817;border-radius:14px;padding:4px;gap:4px}
.seg button{flex:1;border:0;border-radius:11px;background:none;color:#9dadaa;padding:10px 8px;cursor:pointer;
font:600 14px system-ui,sans-serif}
.seg button small{display:block;font-weight:400;font-size:12px;color:#667774;margin-top:2px}
.seg button.on{background:#24403b;color:#e2eae8}.seg button.on small{color:#9dadaa}
.seg button small.err{color:#ff8e85}
.where .link{margin-top:12px;font-size:13px}
footer{padding:20px;text-align:center}
@media (min-width:700px) and (min-height:700px){main{flex:none;margin:auto 0;padding-top:24px}}
@media (hover:none){.desk{display:none}}
[hidden]{display:none!important}
</style></head><body><main>
<header><img src="/logo.png" alt="" onerror="this.remove()"><div><h1 id="alias"></h1><div class="dim" id="sub"></div></div></header>
<section class="card" id="ready">
<label class="drop" id="drop">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 16V4M7 9l5-5 5 5"/><path d="M4 16v3a1 1 0 0 0 1 1h14a1 1 0 0 0 1-1v-3"/></svg>
<h2 id="to"></h2><div class="dim desk">Drop files here, or</div>
<span class="btn inline">Choose files</span><input id="pick" type="file" multiple></label>
</section>
<section class="card" id="review" hidden>
<div class="head"><b id="count"></b><button class="link" id="clear">Clear all</button></div>
<div id="files"></div>
<label class="add"><span>+</span>Add more<input id="more" type="file" multiple></label>
<div class="where" id="where" hidden>
<div class="faint" id="whereLabel">Install games to</div>
<div class="seg" id="seg"><button data-v="sd">SD card<small></small></button><button data-v="system">System memory<small></small></button></div>
<button class="link" id="mode"></button>
</div>
<button class="btn" id="send">Send</button>
</section>
<section class="card" id="sending" hidden>
<div class="head"><b id="status"></b><span class="faint" id="amount"></span></div>
<div class="faint" id="hint" hidden>Choose “Always accept” on the Switch to skip this next time.</div>
<div id="progress"></div>
<button class="btn ghost" id="cancel">Cancel</button>
<button class="btn" id="again" hidden>Send more</button>
</section>
<section class="card" id="share" hidden></section>
</main>
<footer class="faint">LocalSend NX · files go straight to the Switch over your Wi‑Fi</footer>
<script>
const S = __STATE__;
const $ = id => document.getElementById(id);
const X = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round"><path d="M6 6l12 12M18 6L6 18"/></svg>';
const DOWN = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 4v12M7 11l5 5 5-5M5 20h14"/></svg>';
let list = [], pin = '', xhrs = [], session = null, sending = false, stopped = false;
let target = localStorage.getItem('lsnx-install') || 'sd';
if (!['sd','system','save'].includes(target)) target = 'sd';
$('alias').textContent = S.alias;
$('sub').textContent = S.share ? 'is sharing files with you' : S.trusted ? 'Trusted · files arrive without asking' : 'LocalSend NX on Nintendo Switch';
// The pairing secret from the QR code isn't needed once the browser is trusted.
if (location.search) history.replaceState(null, '', '/');
const ua = navigator.userAgent, has = s => ua.includes(s);
const OS = has('iPhone') ? 'iPhone' : has('iPad') ? 'iPad' : has('Android') ? 'Android' : has('CrOS') ? 'ChromeOS'
  : has('Mac OS X') ? 'Mac' : has('Windows') ? 'Windows' : has('Linux') ? 'Linux' : 'Browser';
const BROWSER = (has('Edg/') ? 'Edge' : has('OPR/') ? 'Opera' : has('Firefox/') || has('FxiOS/') ? 'Firefox'
  : has('Chrome/') || has('CriOS/') ? 'Chrome' : has('Safari/') ? 'Safari' : 'Browser') + (OS === 'Browser' ? '' : ' on ' + OS);
$('to').textContent = 'Send files to ' + S.alias;
function size(n){const u=['B','KB','MB','GB'];let i=0;while(n>=1024&&i<3){n/=1024;i++}return (i?n.toFixed(1):n)+' '+u[i]}
function uid(){return Math.random().toString(36).slice(2)+Date.now().toString(36)}
function el(tag,cls,text){const e=document.createElement(tag);if(cls)e.className=cls;if(text!=null)e.textContent=text;return e}
function badge(name){const m=/\.([a-z0-9]{1,4})$/i.exec(name);return el('div','ext',m?m[1]:'file')}
function show(id){for(const v of ['ready','review','sending','share'])$(v).hidden=v!==id}
function add(files){
  for(const f of files)if(!list.some(x=>x.file.name===f.name&&x.file.size===f.size))list.push({file:f,id:uid()});
  render();lookUp(list);
}
function render(){
  if(S.share)return;
  if(!list.length){show('ready');return}
  show('review');
  const total=list.reduce((n,x)=>n+x.file.size,0);
  $('count').innerHTML='';$('count').append(list.length+(list.length==1?' file ':' files '),el('span','faint','· '+size(total)));
  const box=$('files');box.innerHTML='';
  list.forEach((x,i)=>{
    const row=el('div','row'),info=el('div','info'),rm=el('button','x');
    info.append(el('div','title',label(x)),el('div','faint',details(x)));
    rm.innerHTML=X;rm.title='Remove';rm.onclick=()=>{list.splice(i,1);render()};
    row.append(thumb(x),info,rm);box.append(row);
  });
  const games=list.filter(x=>isPackage(x.file.name));
  $('where').hidden=!S.install||!games.length;
  if(S.install&&games.length){
    const bytes=games.reduce((n,x)=>n+x.file.size,0);
    $('seg').hidden=target==='save';
    $('whereLabel').textContent=target==='save'?(games.length==1?'The game is saved as a file.':'Games are saved as files.'):'Install games to';
    $('mode').textContent=target==='save'?'Install instead':'Send games as files instead';
    for(const b of $('seg').children){
      const free=S.install[b.dataset.v],small=b.querySelector('small');
      b.classList.toggle('on',b.dataset.v===target);
      small.textContent=free>=0?size(free)+' free':'';small.classList.toggle('err',free>=0&&free<bytes);
    }
  }
  const install=S.install&&games.length&&target!=='save';
  $('send').textContent=install?'Send and install':list.length==1?'Send':'Send '+list.length+' files';
}
function choose(v){target=v;localStorage.setItem('lsnx-install',v);if(v!=='save')localStorage.setItem('lsnx-storage',v);render()}
for(const b of $('seg').children)b.onclick=()=>choose(b.dataset.v);
$('mode').onclick=()=>choose(target==='save'?(localStorage.getItem('lsnx-storage')||'sd'):'save');
$('pick').onchange=$('more').onchange=e=>{add([...e.target.files]);e.target.value=''};
$('clear').onclick=()=>{list=[];render()};
addEventListener('dragover',e=>{e.preventDefault();if(!sending&&!S.share)$('drop').classList.add('over')});
addEventListener('dragleave',e=>{if(!e.relatedTarget)$('drop').classList.remove('over')});
addEventListener('drop',e=>{e.preventDefault();$('drop').classList.remove('over');if(!sending&&!S.share&&e.dataTransfer.files.length)add([...e.dataTransfer.files])});

function put(url,x,update){return new Promise((ok,no)=>{const r=new XMLHttpRequest();xhrs.push(r);r.open('POST',url);
  r.upload.onprogress=e=>update(e.loaded);r.onload=()=>r.status<300?ok():no(new Error('Error '+r.status));
  r.onerror=()=>no(new Error('Connection lost'));r.onabort=()=>no(new Error('Canceled'));r.send(x.file)})}
// A package starts with a list of the files inside it. Packages with a ticket are named after their title id in it;
// packages without one can be read by the Switch right away, so their small parts go first to show their name and icon.
async function readPackage(f){
  const u32=(v,o)=>v.getUint32(o,true);
  let v=new DataView(await f.slice(0,16).arrayBuffer());
  if(v.byteLength<16||u32(v,0)!==0x30534650)return null;
  const n=u32(v,4),strs=u32(v,8);
  if(!n||n>1000||strs>65536)return null;
  const head=16+n*24+strs;
  v=new DataView(await f.slice(0,head).arrayBuffer());
  if(v.byteLength<head)return null;
  const bytes=new Uint8Array(v.buffer),parts=[];let titleId='',ticket=false;
  for(let i=0;i<n;i++){
    const e=16+i*24,at=head+u32(v,e)+u32(v,e+4)*4294967296,size=u32(v,e+8)+u32(v,e+12)*4294967296;
    let a=16+n*24+u32(v,e+16),b=a;while(b<head&&bytes[b])b++;
    const name=new TextDecoder().decode(bytes.subarray(a,b)).toLowerCase(),m=/^([0-9a-f]{16})[0-9a-f]{16}\.tik$/.exec(name);
    if(m){ticket=true;if(!/^0+$/.test(m[1]))titleId=m[1]}
    else if(name.endsWith('.nca')&&!name.endsWith('.cnmt.nca')&&size<=4194304&&at+size<=f.size)parts.push({at,size});
  }
  parts.sort((x,y)=>x.size-y.size);
  return {titleId,parts:ticket?[]:parts.slice(0,4)};
}
const isPackage=name=>/\.(nsp|nsz|xci)$/i.test(name);
const KINDS={128:'Game',129:'Update',130:'DLC',132:'DLC update'};
let lookups=Promise.resolve();
// Packages are looked up one at a time, as soon as they're added.
function lookUp(items){
  for(const x of items){
    if(!isPackage(x.file.name)||x.looked)continue;
    x.looked=true;
    lookups=lookups.then(()=>describe(x)).catch(()=>{});
  }
  return lookups;
}
async function describe(x){
  if(!list.includes(x)&&!sending)return;
  const f=x.file;let pk=null;try{if(!/\.xci$/i.test(f.name))pk=await readPackage(f)}catch(e){}
  const url='/api/localsend-nx/v1/peek?name='+encodeURIComponent(f.name)+'&size='+f.size+(pk&&pk.titleId?'&titleId='+pk.titleId:'')+(pin?'&pin='+encodeURIComponent(pin):'');
  const start=Date.now();let v=null;
  for(const p of pk?pk.parts:[]){
    if(Date.now()-start>15000)break;
    const r=await fetch(url,{method:'POST',body:f.slice(p.at,p.at+p.size)});
    if(r.status===401){x.looked=false;return}
    if(!r.ok)return;
    v=await r.json();if(v.found)break;
  }
  if(!v||!v.found){
    const r=await fetch(url,{method:'POST'});
    if(r.status===401){x.looked=false;return}
    if(!r.ok)return;
    v=await r.json();
  }
  if(v.title||v.icon){x.pkg=v;if(!sending)render()}
}
function thumb(x){
  if(!x.pkg||!x.pkg.icon)return badge(x.file.name);
  const img=el('img','art');img.alt='';img.src='data:image/jpeg;base64,'+x.pkg.icon;return img;
}
function label(x){return x.pkg&&x.pkg.title?x.pkg.title:x.file.name}
function details(x){
  const d=[];if(x.pkg){if(KINDS[x.pkg.type])d.push(KINDS[x.pkg.type]);if(x.pkg.version)d.push(x.pkg.version)}
  d.push(size(x.file.size));return d.join(' · ');
}
function status(text,amount){$('status').textContent=text;$('amount').textContent=amount||''}
async function send(){
  sending=true;stopped=false;session=null;xhrs=[];
  const items=list.slice();
  show('sending');$('cancel').hidden=false;$('again').hidden=true;
  const box=$('progress');box.innerHTML='';
  for(const x of items){
    const row=el('div','row'),info=el('div','info');x.bar=el('i');const bar=el('div','bar');bar.append(x.bar);
    x.note=el('div','faint','Waiting');x.state=el('span','faint',size(x.file.size));
    info.append(el('div','title',label(x)),x.note);row.append(thumb(x),info,x.state);box.append(row);x.barBox=bar;
  }
  status(S.trusted?'Starting…':'Waiting for '+S.alias+' to accept…');
  $('hint').hidden=S.trusted;
  await lookUp(items);
  if(stopped)return;
  const files={},byId={};
  for(const x of items){byId[x.id]=x;files[x.id]={id:x.id,fileName:x.file.name,size:x.file.size,fileType:x.file.type||'application/octet-stream'}}
  const info={alias:BROWSER,version:'2.1',deviceModel:OS,deviceType:'web',fingerprint:uid(),port:0,protocol:location.protocol==='https:'?'https':'http',download:false};
  let r;
  const q=new URLSearchParams({browser:'1'});if(pin)q.set('pin',pin);
  const installing=S.install&&items.some(x=>isPackage(x.file.name))&&target!=='save';
  if(S.install)q.set('install',target);
  try{r=await fetch('/api/localsend/v2/prepare-upload?'+q,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({info,files})})}
  catch(e){return finish('Connection lost',true)}
  if(stopped)return;
  if(r.status===401){const p=prompt('PIN');if(p){pin=p;return send()}return finish('PIN required',true)}
  if(!r.ok){let m='Error '+r.status;try{m=(await r.json()).message||m}catch(e){}return finish(r.status===403?'Declined':m,true)}
  const v=await r.json();session=v.sessionId;
  $('hint').hidden=true;
  const total=items.reduce((n,x)=>n+x.file.size,0);let done=0,failed=0,i=0;
  for(const [id,token] of Object.entries(v.files)){
    const x=byId[id];if(!x||stopped)continue;i++;
    status('Sending '+i+' of '+items.length,size(done)+' of '+size(total));
    x.note.replaceWith(x.barBox);x.state.textContent='0%';
    try{
      await put('/api/localsend/v2/upload?sessionId='+encodeURIComponent(session)+'&fileId='+encodeURIComponent(id)+'&token='+encodeURIComponent(token),x,n=>{
        const p=n/Math.max(1,x.file.size);x.bar.style.width=(p*100).toFixed(1)+'%';x.state.textContent=Math.floor(p*100)+'%';
        $('amount').textContent=size(done+n)+' of '+size(total);
      });
      x.barBox.replaceWith(el('div','faint',details(x)));x.state.className='ok';
      x.state.textContent=installing&&isPackage(x.file.name)?'Installed ✓':'Sent ✓';
    }catch(e){if(stopped)return;failed++;x.barBox.replaceWith(el('div','faint err',e.message));x.state.textContent=''}
    done+=x.file.size;
  }
  for(const x of items)if(!v.files[x.id]){x.note.textContent='Not accepted';x.state.textContent=''}
  finish(failed?failed+' of '+items.length+' failed':installing?'Done ✓':'Sent ✓',false);
}
function finish(text,error){
  sending=false;$('hint').hidden=true;status(text);$('status').className=error?'err':'';
  $('cancel').hidden=true;$('again').hidden=false;$('again').textContent=error?'Back':'Send more';
  if(!error)list=[];
}
$('send').onclick=send;
$('again').onclick=()=>{$('status').className='';render()};
$('cancel').onclick=()=>{
  stopped=true;for(const r of xhrs)r.abort();
  if(session)fetch('/api/localsend/v2/cancel?sessionId='+encodeURIComponent(session),{method:'POST'}).catch(()=>{});
  finish('Canceled',true);
};

async function share(){
  const box=$('share');show('share');box.innerHTML='';
  const wait=el('div','dim','Waiting for '+S.alias+' to allow this download…');wait.style.padding='16px 0 4px';box.append(wait);
  let r,v;
  try{r=await fetch('/api/localsend/v2/prepare-download',{method:'POST'});v=await r.json()}
  catch(e){wait.className='err';wait.textContent='Connection lost';return}
  if(!r.ok){wait.className='err';wait.textContent=v.message||('Error '+r.status);return}
  const files=Object.values(v.files),total=files.reduce((n,f)=>n+f.size,0);
  box.innerHTML='';const head=el('div','head'),b=el('b',null,files.length+(files.length==1?' file':' files'));
  head.append(b,el('span','faint',size(total)));box.append(head);
  const links=[];
  for(const f of files){
    const row=el('div','row'),info=el('div','info'),a=el('a','icon');
    info.append(el('div','title',f.fileName.split('/').pop()),el('div','faint',size(f.size)));
    a.innerHTML=DOWN;a.title='Download';
    a.href='/api/localsend/v2/download?sessionId='+encodeURIComponent(v.sessionId)+'&fileId='+encodeURIComponent(f.id);
    a.download=f.fileName.split('/').pop();links.push(a);row.append(badge(f.fileName),info,a);box.append(row);
  }
  if(files.length>1){
    const all=el('button','btn','Download all');
    all.onclick=async()=>{for(const a of links){a.click();await new Promise(ok=>setTimeout(ok,600))}};
    box.append(all);
  }
}
if(S.share)share();else render();
</script></body></html>
)HTML";

bool Core::startShare(const std::vector<SendItem>& items, std::string* error) {
    std::vector<TransferFile> files = buildTransferFiles(items);
    if (files.empty()) {
        if (error) *error = "Nothing to share.";
        return false;
    }
    for (auto& f : files) f.dto.hasPreview = false;
    std::lock_guard<std::mutex> lock(mutex_);
    Share s;
    s.active = true;
    s.sessionId = util::uuidV4();
    s.fileCount = files.size();
    for (const auto& f : files) s.totalBytes += f.dto.size;
    s.files = std::move(files);
    s.revision = share_.revision + 1;
    share_ = std::move(s);
    return true;
}

void Core::stopShare() {
    std::lock_guard<std::mutex> lock(mutex_);
    share_.active = false;
    share_.visitors.clear();
    share_.revision++;
}

Share Core::share() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Share s;
    s.active = share_.active;
    s.sessionId = share_.sessionId;
    s.fileCount = share_.fileCount;
    s.totalBytes = share_.totalBytes;
    s.visitors = share_.visitors;
    s.revision = share_.revision;
    return s;
}

void Core::decideVisitor(const std::string& ip, bool allow) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : share_.visitors) {
        if (v.ip == ip && v.state == VisitorState::Pending) v.state = allow ? VisitorState::Allowed : VisitorState::Denied;
    }
}

std::string Core::webAddress() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (localIp_.empty()) return "";
    return util::format("%s://%s:%u", settings_.encryption ? "https" : "http", localIp_.c_str(), unsigned(settings_.port));
}

std::string Core::webLink() const {
    std::string address = webAddress();
    if (address.empty()) return "";
    std::lock_guard<std::mutex> lock(mutex_);
    return address + "/?pair=" + pairKey_;
}

static constexpr const char* kTrustCookie = "lsnx_trust";

// The hash of the trust cookie `req` carries, empty without one.
static std::string trustHash(const http::Request& req) {
    std::string secret = util::cookie(req.headers.get("Cookie"), kTrustCookie);
    if (secret.size() != 64) return "";
    tls::Sha256 hash;
    hash.update(secret.data(), secret.size());
    return hash.finishHex();
}

bool Core::trustedBrowser(const http::Request& req) const {
    std::string hex = trustHash(req);
    if (hex.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& b : settings_.trustedBrowsers) {
        if (util::iequals(b.hash, hex)) return true;
    }
    return false;
}

void Core::noteBrowserUsed(const http::Request& req) {
    std::string hex = trustHash(req);
    if (hex.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& b : settings_.trustedBrowsers) {
        if (util::iequals(b.hash, hex)) {
            b.lastUsed = int64_t(time(nullptr));
            settings_.save(settingsPath());
            return;
        }
    }
}

std::string Core::trustBrowser(const http::Request& req) {
    std::string secret = util::randomHex(32);
    tls::Sha256 hash;
    hash.update(secret.data(), secret.size());
    TrustedBrowser b;
    b.hash = hash.finishHex();
    b.name = util::browserName(req.headers.get("User-Agent"));
    b.added = int64_t(time(nullptr));
    b.lastUsed = b.added;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_.trustedBrowsers.push_back(b);
        // Oldest first; a few dozen is more than anyone uses.
        if (settings_.trustedBrowsers.size() > 32) settings_.trustedBrowsers.erase(settings_.trustedBrowsers.begin());
        settings_.save(settingsPath());
    }
    log("Trusted %s", b.name.c_str());
    // Cookies are kept per host rather than per port; five years, as long as the Switch keeps its address.
    return util::format("Set-Cookie: %s=%s; Max-Age=157680000; Path=/; HttpOnly; SameSite=Strict\r\n", kTrustCookie, secret.c_str());
}

void Core::handleWebPage(net::Stream& s, const http::Request& req, bool& keepAlive) {
    json::Value state = json::Value::object();
    bool trusted = trustedBrowser(req);
    std::string cookie;
    std::string pair = req.param("pair");
    if (!trusted && !pair.empty()) {
        bool match;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            match = pair == pairKey_;
        }
        if (match) {
            cookie = trustBrowser(req);
            trusted = true;
        }
    }
    state.set("trusted", trusted);
    nsp::Installer* installer;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state.set("alias", settings_.alias);
        state.set("share", share_.active);
        installer = installer_;
    }
    if (installer) {
        // Free space of each place games can be installed to; -1 when unknown.
        json::Value install = json::Value::object();
        uint64_t free = 0;
        install.set("sd", installer->freeSpace(nsp::Storage::SdCard, free) ? json::Value(double(free)) : json::Value(-1));
        install.set("system", installer->freeSpace(nsp::Storage::System, free) ? json::Value(double(free)) : json::Value(-1));
        state.set("install", install);
    }
    std::string js = state.dump();
    // Keeps a "</script>" inside the alias from ending the script.
    std::string safe;
    for (size_t i = 0; i < js.size(); i++) {
        if (js[i] == '<' && i + 1 < js.size() && js[i + 1] == '/') safe += "<\\";
        else safe += js[i];
    }
    std::string page = kWebPage;
    page.replace(page.find("__STATE__"), 9, safe);
    http::writeResponse(s, 200, page, "text/html; charset=utf-8", keepAlive, cookie);
}

void Core::setAssetDir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(mutex_);
    assetDir_ = dir;
}

void Core::handleLogo(net::Stream& s, bool& keepAlive) {
    std::string dir;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dir = assetDir_;
    }
    std::string png;
    if (dir.empty() || !util::readFile(util::joinPath(dir, "logo.png"), png)) {
        http::writeJsonError(s, 404, "Not found", keepAlive);
        return;
    }
    http::writeResponse(s, 200, png, "image/png", keepAlive);
}

void Core::handlePrepareDownload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip,
                                 bool& keepAlive) {
    body.drain();
    bool trusted = trustedBrowser(req);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!share_.active) {
            http::writeJsonError(s, 403, "Nothing is shared right now", keepAlive);
            return;
        }
        bool known = false;
        for (auto& v : share_.visitors) {
            if (v.ip != ip) continue;
            known = true;
            if (trusted) v.state = VisitorState::Allowed;
        }
        if (!known) {
            ShareVisitor v;
            v.ip = ip;
            if (trusted) v.state = VisitorState::Allowed;
            share_.visitors.push_back(v);
        }
    }
    log("Share link opened from %s", ip.c_str());
    DeviceInfo me = self();
    // Wait for the user to allow or deny this browser.
    uint64_t deadline = plat::nowMs() + 120000;
    while (!serverStop_ && plat::nowMs() < deadline) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            VisitorState state = VisitorState::Denied;
            for (const auto& v : share_.visitors) {
                if (v.ip == ip) state = v.state;
            }
            if (!share_.active || state == VisitorState::Denied) {
                http::writeJsonError(s, 403, "The download was not allowed", keepAlive);
                return;
            }
            if (state == VisitorState::Allowed) {
                json::Value files = json::Value::object();
                for (const auto& f : share_.files) files.set(f.dto.id, f.dto.toJson());
                json::Value out = json::Value::object();
                out.set("info", me.toJson(DeviceInfo::Shape::RegisterReply));
                out.set("sessionId", share_.sessionId);
                out.set("files", files);
                http::writeResponse(s, 200, out.dump(), "application/json", keepAlive);
                return;
            }
        }
        plat::sleepMs(100);
    }
    http::writeJsonError(s, 408, "No answer from the Switch", keepAlive);
}

void Core::handleDownload(net::Stream& s, const http::Request& req, const std::string& ip, bool& keepAlive) {
    TransferFile file;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        bool allowed = false;
        for (const auto& v : share_.visitors) allowed = allowed || (v.ip == ip && v.state == VisitorState::Allowed);
        if (share_.active && allowed && req.param("sessionId") == share_.sessionId) {
            for (const auto& f : share_.files) {
                if (f.dto.id == req.param("fileId")) {
                    file = f;
                    found = true;
                }
            }
        }
        if (found) {
            for (auto& v : share_.visitors) {
                if (v.ip == ip) v.downloads++;
            }
        }
    }
    if (!found) {
        http::writeJsonError(s, 403, "Not allowed", keepAlive);
        return;
    }
    std::string name = util::baseName(file.dto.fileName);
    std::string head = util::format("HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %llu\r\n"
                                    "Content-Disposition: attachment; filename*=UTF-8''%s\r\nConnection: %s\r\n\r\n",
                                    file.dto.fileType.c_str(), (unsigned long long)file.dto.size,
                                    util::urlEncode(name).c_str(), keepAlive ? "keep-alive" : "close");
    if (!s.writeAll(head.data(), head.size())) {
        keepAlive = false;
        return;
    }
    if (file.path.empty()) {
        if (!s.writeAll(file.text.data(), file.text.size())) keepAlive = false;
        return;
    }
    FILE* in = fopen(file.path.c_str(), "rb");
    if (!in) {
        keepAlive = false;
        return;
    }
    std::vector<char> buf(128 * 1024);
    uint64_t left = file.dto.size;
    while (left > 0) {
        size_t n = fread(buf.data(), 1, size_t(std::min<uint64_t>(left, buf.size())), in);
        if (n == 0 || !s.writeAll(buf.data(), n)) {
            keepAlive = false;
            break;
        }
        left -= n;
    }
    fclose(in);
    log("Shared %s with %s", name.c_str(), ip.c_str());
}

// A control NCA is a few hundred KB; this leaves room for icons in many languages.
static constexpr size_t kMaxPeekBody = 4 * 1024 * 1024;
static constexpr size_t kMaxPeeks = 16;

void Core::handlePeek(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip, bool& keepAlive) {
    std::string nca;
    if (!body.readAll(nca, kMaxPeekBody)) {
        keepAlive = false;
        http::writeJsonError(s, 413, "Too large", keepAlive);
        return;
    }
    Settings st = settings();
    if (st.requirePin && !st.pin.empty() && req.param("pin") != st.pin && !trustedBrowser(req)) {
        http::writeJsonError(s, 401, "PIN required", keepAlive);
        return;
    }
    std::string name = req.param("name");
    uint64_t size = strtoull(req.param("size").c_str(), nullptr, 10);
    uint64_t hint = strtoull(req.param("titleId").c_str(), nullptr, 16);
    if (!nsp::isPackageName(name)) {
        http::writeJsonError(s, 400, "Not a package", keepAlive);
        return;
    }
    nsp::Installer* installer;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        installer = installer_;
    }
    nsp::PackageInfo info;
    bool found = false;
    if (installer && !nca.empty()) {
        std::lock_guard<std::mutex> lock(peekMutex_);
        found = installer->peek(nca, hint, info) && (!info.title.empty() || !info.icon.empty());
    }
    if (!found) info = nsp::PackageInfo();
    if (!info.titleId) info.titleId = hint;
    if (found) log("Read the details of %s before it was sent: %s", name.c_str(), info.title.c_str());
    nsp::PackageInfo stored;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(peeks_.begin(), peeks_.end(),
                               [&](const Peek& p) { return p.ip == ip && p.name == name && p.size == size; });
        if (it == peeks_.end()) {
            peeks_.push_back({ip, name, size, std::move(info)});
            if (peeks_.size() > kMaxPeeks) peeks_.pop_front();
        } else if (found) {
            if (!info.titleId) info.titleId = it->info.titleId;
            it->info = std::move(info);
        } else if (!it->info.titleId) {
            it->info.titleId = info.titleId;
        }
        it = std::find_if(peeks_.begin(), peeks_.end(), [&](const Peek& p) { return p.ip == ip && p.name == name && p.size == size; });
        if (it != peeks_.end()) stored = it->info;
    }
    json::Value reply = json::Value::object();
    reply.set("found", found);
    if (installer) {
        // An empty request asks for whatever else is known, which may take an online lookup.
        nsp::PackageInfo d = describePackage(installer, name, stored, nca.empty());
        if (!d.title.empty()) reply.set("title", d.title);
        if (!d.types.empty()) reply.set("type", int(d.types[0]));
        if (!d.displayVersion.empty()) reply.set("version", d.displayVersion);
        if (!d.icon.empty()) reply.set("icon", util::base64(d.icon));
    }
    http::writeResponse(s, 200, reply.dump(), "application/json", keepAlive);
}

void Core::setTitleLookup(std::shared_ptr<TitleLookup> titles) {
    std::lock_guard<std::mutex> lock(mutex_);
    titles_ = std::move(titles);
}

nsp::PackageInfo Core::describePackage(nsp::Installer* installer, const std::string& name, const nsp::PackageInfo& peeked, bool lookUp) {
    uint64_t id = 0;
    bool hasVersion = false;
    uint32_t version = 0;
    nsp::parseFileName(name, id, hasVersion, version);
    bool idInName = id != 0;
    if (!id) id = peeked.titleId;
    nsp::PackageInfo d = peeked;
    // The console knows the titles that are installed; otherwise describe() only has the name.
    nsp::PackageInfo console = installer->describe(idInName || !id ? name : util::format("[%016llX].nsp", (unsigned long long)id));
    std::string nameTitle = nsp::titleFromFileName(name);
    if (!console.installedVersion.empty()) {
        if (d.title.empty()) d.title = console.title;
        if (d.icon.empty()) d.icon = console.icon;
    }
    std::shared_ptr<TitleLookup> titles;
    bool online;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        titles = titles_;
        online = settings_.lookupTitles;
    }
    if (lookUp && id && online && titles && (d.title.empty() || d.icon.empty())) {
        uint64_t applicationId = nsp::applicationId(nsp::guessType(id), id);
        uint64_t deadline = plat::nowMs() + 5000;
        TitleLookup::Title t = titles->get(applicationId);
        while (t.state == TitleLookup::Title::State::Pending && plat::nowMs() < deadline && !serverStop_) {
            plat::sleepMs(100);
            t = titles->get(applicationId);
        }
        if (t.state == TitleLookup::Title::State::Found) {
            if (d.title.empty()) d.title = t.name;
            if (d.icon.empty()) d.icon = t.icon;
        }
    }
    if (d.title.empty()) d.title = nameTitle;
    if (d.types.empty() && id) d.types.push_back(nsp::guessType(id));
    d.titleId = id;
    return d;
}

bool Core::packagePeek(const std::string& ip, const std::string& name, uint64_t size, nsp::PackageInfo& out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& p : peeks_) {
        if (p.ip == ip && p.name == name && p.size == size) {
            out = p.info;
            return true;
        }
    }
    return false;
}

} // namespace ls
