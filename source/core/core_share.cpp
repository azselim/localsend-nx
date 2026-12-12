#include <algorithm>
#include <cstdio>

#include "core.hpp"
#include "http.hpp"
#include "json.hpp"
#include "net.hpp"
#include "util.hpp"

namespace ls {

// One page for browsers: downloads what is shared, or sends files to this device through the upload API.
static const char* kWebPage = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>LocalSend NX</title>
<style>
body{margin:0;background:#0e1514;color:#e2eae8;font:16px system-ui,-apple-system,sans-serif}
main{max-width:640px;margin:0 auto;padding:28px 20px}
h1{font-size:26px;margin:0 0 4px}.dim{color:#9dadaa}.faint{color:#667774;font-size:13px}
.card{background:#182421;border-radius:16px;padding:16px 18px;margin:14px 0}
.row{display:flex;align-items:center;gap:12px;padding:10px 0;border-top:1px solid #22302e}
.row:first-child{border-top:0}.name{flex:1;word-break:break-all}
a.btn,button,label.btn{background:#4fd1bf;color:#00201c;border:0;border-radius:999px;padding:10px 18px;font-weight:600;
text-decoration:none;font-size:15px;cursor:pointer;display:inline-block}
input[type=file]{display:none}progress{width:100%;accent-color:#4fd1bf}.err{color:#ff8e85}
</style></head><body><main>
<h1 id="title"></h1><div class="dim" id="sub"></div>
<div id="share" class="card" hidden></div>
<div id="upload" class="card">
<p style="margin-top:0">Send files to <b id="name2"></b></p>
<label class="btn">Choose files<input id="pick" type="file" multiple></label>
<div id="up"></div></div>
<p class="faint">LocalSend NX (unofficial). Files go straight to the Switch over your local network.</p>
</main><script>
const S = __STATE__;
const $ = id => document.getElementById(id);
$('title').textContent = S.alias; $('name2').textContent = S.alias;
$('sub').textContent = S.share ? 'is sharing files with you' : 'LocalSend NX on Nintendo Switch';
function size(n){const u=['B','KB','MB','GB'];let i=0;while(n>=1024&&i<3){n/=1024;i++}return (i?n.toFixed(1):n)+' '+u[i]}
async function share(){
  const box=$('share'); box.hidden=false; box.innerHTML='<span class="dim">Waiting for '+S.alias.replace(/</g,'&lt;')+' to allow this download...</span>';
  try{
    const r=await fetch('/api/localsend/v2/prepare-download',{method:'POST'});
    const v=await r.json();
    if(!r.ok){box.innerHTML='<span class="err"></span>';box.firstChild.textContent=v.message||('Error '+r.status);return}
    box.innerHTML='';
    for(const f of Object.values(v.files)){
      const row=document.createElement('div');row.className='row';
      const n=document.createElement('div');n.className='name';n.textContent=f.fileName;
      const s=document.createElement('span');s.className='faint';s.textContent=size(f.size);
      const a=document.createElement('a');a.className='btn';a.textContent='Download';
      a.href='/api/localsend/v2/download?sessionId='+encodeURIComponent(v.sessionId)+'&fileId='+encodeURIComponent(f.id);
      a.download=f.fileName.split('/').pop();row.append(n,s,a);box.append(row);
    }
  }catch(e){box.innerHTML='<span class="err">Connection lost</span>'}
}
function uid(){return Math.random().toString(36).slice(2)+Date.now().toString(36)}
function put(url,file,bar){return new Promise((ok,no)=>{const x=new XMLHttpRequest();x.open('POST',url);
  x.upload.onprogress=e=>{bar.value=e.loaded/Math.max(1,e.total)};x.onload=()=>x.status<300?ok():no(new Error('Error '+x.status));
  x.onerror=()=>no(new Error('Connection lost'));x.send(file)})}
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
async function peek(list,pin){
  const start=Date.now();
  for(const f of list){
    if(!/\.ns[pz]$/i.test(f.name))continue;
    let pk=null;try{pk=await readPackage(f)}catch(e){}
    if(!pk||(!pk.titleId&&!pk.parts.length))continue;
    const url='/api/localsend-nx/v1/peek?name='+encodeURIComponent(f.name)+'&size='+f.size+(pk.titleId?'&titleId='+pk.titleId:'')+(pin?'&pin='+encodeURIComponent(pin):'');
    try{
      if(!pk.parts.length){if((await fetch(url,{method:'POST'})).status===401)return;continue}
      for(const p of pk.parts){
        if(Date.now()-start>15000)return;
        const r=await fetch(url,{method:'POST',body:f.slice(p.at,p.at+p.size)});
        if(r.status===401||r.status===404)return;
        if(r.ok&&(await r.json()).found)break;
      }
    }catch(e){return}
  }
}
async function upload(list,pin){
  const out=$('up');out.innerHTML='<p class="dim">Waiting for '+S.alias.replace(/</g,'&lt;')+' to accept...</p>';
  await peek(list,pin);
  const files={},byId={};
  for(const f of list){const id=uid();byId[id]=f;files[id]={id,fileName:f.name,size:f.size,fileType:f.type||'application/octet-stream'}}
  const info={alias:'Web browser',version:'2.1',deviceModel:navigator.platform||'Browser',deviceType:'web',fingerprint:uid(),port:0,protocol:location.protocol==='https:'?'https':'http',download:false};
  const q=pin?'?pin='+encodeURIComponent(pin):'';
  const r=await fetch('/api/localsend/v2/prepare-upload'+q,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({info,files})});
  if(r.status===401){const p=prompt('PIN');if(p)return upload(list,p);out.textContent='';return}
  if(!r.ok){let m='Error '+r.status;try{m=(await r.json()).message||m}catch(e){}out.innerHTML='<p class="err"></p>';out.firstChild.textContent=r.status===403?'Declined':m;return}
  const v=await r.json();out.innerHTML='';
  for(const [id,token] of Object.entries(v.files)){
    const row=document.createElement('div');row.className='row';const n=document.createElement('div');n.className='name';
    n.textContent=byId[id].name;const bar=document.createElement('progress');bar.value=0;bar.max=1;n.append(bar);row.append(n);out.append(row);
    try{await put('/api/localsend/v2/upload?sessionId='+encodeURIComponent(v.sessionId)+'&fileId='+encodeURIComponent(id)+'&token='+encodeURIComponent(token),byId[id],bar);
      n.firstChild.textContent=byId[id].name+' \u2713'}catch(e){n.append(' '+e.message)}
  }
}
$('pick').onchange=e=>{if(e.target.files.length)upload([...e.target.files]);e.target.value=''};
if(S.share)share();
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

void Core::handleWebPage(net::Stream& s, bool& keepAlive) {
    json::Value state = json::Value::object();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state.set("alias", settings_.alias);
        state.set("share", share_.active);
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
    http::writeResponse(s, 200, page, "text/html; charset=utf-8", keepAlive);
}

void Core::handlePrepareDownload(net::Stream& s, http::BodyReader& body, const http::Request& req, const std::string& ip,
                                 bool& keepAlive) {
    body.drain();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!share_.active) {
            http::writeJsonError(s, 403, "Nothing is shared right now", keepAlive);
            return;
        }
        bool known = false;
        for (const auto& v : share_.visitors) known = known || v.ip == ip;
        if (!known) {
            ShareVisitor v;
            v.ip = ip;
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
    if (st.requirePin && !st.pin.empty() && req.param("pin") != st.pin) {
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
    }
    json::Value reply = json::Value::object();
    reply.set("found", found);
    http::writeResponse(s, 200, reply.dump(), "application/json", keepAlive);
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
