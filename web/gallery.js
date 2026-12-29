'use strict';
// Keep data and selection separate. Changing the active image only changes
// two markers; it must not queue another SD scan or re-download every tile.
const library={
  items:[], total:0,used:0,ready:false,full:false,filter:'all',offset:0,gver:null,
  loading:false,ticket:0,retry:null,version:0,queue:[],worker:false,view:null,
  cur:'',fix:'',detail:0,largeURL:'',detailTimer:0,readingPhoto:false,recent:new Set(),
  fixing:false,deleting:false,loadedAt:0,thumbs:new Map()
};
const QUICK=6;
const tileObserver=typeof IntersectionObserver==='undefined'?null:
  new IntersectionObserver(entries=>{
    for(const e of entries)if(e.isIntersecting) enqueueThumb(e.target);
  },{rootMargin:'220px'});
function activeGallery() {
  return ui.tab==='gallery'||(ui.tab==='home'&&ui.state?.mode===1);
}
// Reuse decoded thumbnails across filtering and tab switches. Never reuse
// them after a list revision, forced rescan or controller restart.
function rememberThumb(name,img) {
  library.thumbs.delete(name);
  library.thumbs.set(name,img);
  if(library.thumbs.size>96)library.thumbs.delete(library.thumbs.keys().next().value);
}
function galleryBusy(yes) {
  library.loading=yes;
  $('reloadGallery').disabled=yes||iBusy||ui.offline;
  $('reloadGallery').classList.toggle('loading',yes);
}
function resetGallery() {
  library.ticket++;
  clearTimeout(library.retry);
  library.ready=library.full=false;
  galleryBusy(false);
  library.thumbs.clear();
  library.items=[];library.queue=[];library.offset=0;library.version++;
  library.view=null;tileObserver?.disconnect();
  $('strip').replaceChildren();$('iwall').replaceChildren();
}
function galleryNotice(message) {
  if(ui.tab==='home') {text('quickStatus',message);show('quickStatus',!!message)}
  else if(ui.tab==='gallery')text('ist',message);
}
function galleryRoute() {
  library.ticket++;
  galleryBusy(false);
  clearTimeout(library.retry);
  library.queue=[];
  tileObserver?.disconnect();
  if(!activeGallery()||ui.offline||!ui.state)return;
  if(library.ready)displayGallery();
  if(!library.ready||ui.state.gver!==library.gver||
      (ui.tab==='gallery'&&Date.now()-library.loadedAt>=15000))imgLs();
}
function galleryState(s,prev,reconnect) {
  const markers=library.cur!==(s.cur||'')||library.fix!==(s.fix||'');
  library.cur=s.cur||'';library.fix=s.fix||'';
  if($('imgv').open&&(markers||reconnect))detailLabels();
  if(!activeGallery()){
    if(library.loading||library.queue.length||prev?.mode!==s.mode)galleryRoute();
    return;
  }
  if(reconnect||!prev||s.mode!==prev.mode||s.rev<prev.rev||s.up<prev.up) galleryRoute();
  else if(s.gver!==prev.gver&&s.gver!==library.gver&&!library.loading)imgLs();
  else if(markers&&library.ready) {
    // A different client may have uploaded a new photo. Keep the last good
    // list on screen while requesting one that contains the visible image.
    const missing=library.cur&&!library.items.some(it=>it.n===library.cur);
    if(missing&&!library.loading)imgLs();
    if(ui.tab==='home'||library.filter!=='all')displayGallery();
    else {
      for(const b of $('iwall').children)markTile(b);
      show('unpin',!!library.fix);
    }
  }
  if(!document.hidden)thumbStep();
}
async function imgLs(attempt=0,force=false) {
  if(!activeGallery()||ui.offline||iBusy)return;
  clearTimeout(library.retry);
  const ticket=++library.ticket;
  const retry=reason=>{
    if(ticket!==library.ticket)return;
    if(attempt>=6){galleryNotice('未能获取完整列表，请稍后刷新图库');return}
    galleryNotice(reason+'，3 秒后自动重试…');
    library.retry=setTimeout(()=>{
      if(ticket===library.ticket&&activeGallery())imgLs(attempt+1,force);
    },3000);
  };
  galleryBusy(true);
  if(!library.ready||ui.tab==='gallery')galleryNotice('正在读取图库…');
  try {
    let start=0,data,total,used,gver;
    const items=[];
    const seen=new Set();
    let bytes=0;
    do {
      data=await request('/api/img?start='+start+(force&&!start?'&refresh=1':''));
      if(ticket!==library.ticket)return;
      // A card read may fail mid-page, or the set of files can change
      // between requests. Never replace the visible list with partial data.
      if(!start){total=data.n;used=data.used;gver=data.gver}
      const valid=Array.isArray(data.items)&&data.n===total&&data.used===used&&data.gver===gver&&
        data.items.every(it=>{
          if(!it.n||seen.has(it.n)||!Number.isSafeInteger(it.s)||it.s<0)return false;
          seen.add(it.n);bytes+=it.s;return true;
        })&&(data.next?data.next>start&&data.next===seen.size&&data.next<total:
          seen.size===total&&bytes===used);
      if(!valid) {
        retry(data.items?'图库有变化':'SD 卡暂时不可用');
        return;
      }
      items.push(...data.items);
      if(!data.next)break;
      start=data.next;
    }while(true);
    const same=library.ready&&gver===library.gver&&items.length===library.items.length&&
      items.every((x,i)=>x.n===library.items[i].n&&x.s===library.items[i].s);
    if(!same||force) {library.version++;library.offset=0;library.thumbs.clear()}
    library.loadedAt=Date.now();
    Object.assign(library,{items,total:data.n,used:data.used,gver,ready:true,full:!data.next});
    displayGallery();
  } catch(e) {
    if(e.status===503)retry('设备正忙');
    else if(ticket===library.ticket)galleryNotice('读取图库失败，'+e.message);
  } finally {if(ticket===library.ticket)galleryBusy(false)}
}
function quickPhotos() {
  const {items,cur}=library;
  const start=Math.max(0,items.findIndex(x=>x.n===cur));
  return items.slice(start).concat(items.slice(0,start));
}
function photosForView() {
  if(ui.tab==='home') {
    return quickPhotos().slice(library.offset,library.offset+QUICK);
  }
  const search=$('search').value.trim().toLowerCase();
  return library.items.filter(it=>{
    const matches=library.filter==='recent'?library.recent.has(it.n):library.filter==='all'||it.n===library[library.filter];
    return matches&&it.n.toLowerCase().includes(search);
  });
}
function markTile(b) {
  const n=b.dataset.name,cur=library.cur===n,fix=library.fix===n;
  b.classList.toggle('cur',cur);b.classList.toggle('fx',fix);
  b.setAttribute('aria-label',n+(cur?'，正在显示':'')+(fix?'，已固定':''));
}
function displayGallery() {
  if(!activeGallery()||!library.ready)return;
  const home=ui.tab==='home',list=photosForView();
  const target=home?$('strip'):$('iwall');
  const same=target.dataset.version===String(library.version)&&list.length===target.childElementCount&&
    list.every((it,i)=>target.children[i].dataset.name===it.n);
  if(!home) {
    text('istn',library.total);
    show('clearFilter',!!$('search').value.trim()||library.filter!=='all');
    text('ist',list.length+' 张照片'+(list.length===library.total?' · '+size(library.used):' · 共 '+library.total+' 张'));
    show('unpin',!!library.fix);
    show('empty',!list.length);
    if(!list.length){
      text('emptyTitle',library.total?'没有符合条件的照片':'图库里还没有照片');
      text('emptyAction',library.total?'查看全部':'上传照片');
    }
  } else {
    show('quickCount',true);text('quickCount',library.total);
    show('quickIndex',library.total>QUICK);
    text('quickIndex',(library.offset/QUICK+1)+' / '+Math.ceil(library.total/QUICK));
    galleryNotice(list.length?'':'图库里还没有照片，上传一张开始播放。');
    show('quickPrev',library.items.length>QUICK);show('quickNext',library.items.length>QUICK);
  }
  if(!same) {
    target.replaceChildren();target.dataset.version=library.version;
    library.queue=[];tileObserver?.disconnect();
    for(const {n,s} of list) {
      const b=button('','tile',()=>ivOpen(n));
      b.title=n;b.dataset.name=n;b.dataset.size=s;
      b.append(element('span','thumb'),element('span','tile-name',n));
      target.append(b);
    }
  }
  for(const b of target.children){
    markTile(b);
    if(b.querySelector('img'))continue;
    const cached=library.thumbs.get(b.dataset.name);
    if(cached)b.firstElementChild.replaceChildren(cached);
    else if(tileObserver)tileObserver.observe(b);else enqueueThumb(b);
  }
}
function enqueueThumb(tile) {
  tileObserver?.unobserve(tile);
  if(!tile.isConnected||tile.dataset.loading||tile.querySelector('img')||library.queue.includes(tile))return;
  library.queue.push(tile);
  thumbStep();
}
function imageURL(n,large=false) {
  return '/api/thumb?name='+encode(n)+(large?'&large=1':'')+'&v='+library.version;
}
// The board has one synchronous HTTP server and shares SD access with the panel.
async function thumbStep() {
  if(library.worker||document.hidden||ui.offline||iBusy||!activeGallery())return;
  library.worker=true;
  try {
    while(library.queue.length&&!document.hidden&&!ui.offline&&!iBusy&&activeGallery()){
      if($('imgv').open||$('crop').open)break;
      const tile=library.queue.shift();
      if(!tile.isConnected||tile.closest('.view').hidden||tile.querySelector('img'))continue;
      tile.dataset.loading='1';
      const frame=tile.firstElementChild,version=library.version;
      const img=new Image();img.alt='';
      for(let attempt=0;attempt<2;attempt++){
        if(!tile.isConnected||tile.closest('.view').hidden)break;
        img.src=imageURL(tile.dataset.name)+'&try='+attempt;
        try {
          await img.decode();
          if(tile.isConnected&&version===library.version){
            frame.replaceChildren(img);
            rememberThumb(tile.dataset.name,img);
          }
          break;
        }catch(e) {
          if(attempt)frame.textContent='点按重试';
          else await new Promise(resolve=>setTimeout(resolve,650));
        }
      }
      delete tile.dataset.loading;
    }
  } finally {library.worker=false}
}
function setFilter(name) {
  library.filter=name;
  for(const b of all('[data-filter]'))pressed(b,b.dataset.filter===name);
  displayGallery();
}
function groupStep(direction) {
  const pages=Math.ceil(library.items.length/QUICK);
  if(!pages)return;
  library.offset=((library.offset/QUICK+direction+pages)%pages)*QUICK;
  displayGallery();
}

function browsing() {
  return ui.tab==='home'?quickPhotos():photosForView();
}
function detailControls() {
  const locked=ui.offline||iBusy||library.deleting||library.fixing;
  $('ivpush').disabled=locked||inProgress()||library.readingPhoto;
  $('ivfix').disabled=locked||ui.state.pending||library.readingPhoto;
  $('ivdel').disabled=locked||library.readingPhoto;
  $('ivedit').disabled=locked||library.readingPhoto;
  text('ivEditLabel',library.readingPhoto?'读取中':'编辑');
}
function detailLabels() {
  const n=library.view,fix=n===library.fix,cur=n===library.cur;
  text('ivn',n);$('ivn').title=n;
  text('ivfix',fix?'取消固定':'固定这张');
  pressed($('ivfix'),fix);
  text('ivpush',cur?'重新上屏':'立即上屏');
  text('ivhint',(cur?'当前画面 · ':'')+(ui.state.mode?
    (fix?'已固定，后续相框轮次都会显示这张照片。':'上屏只显示一次，固定后每轮都显示这张。'):
    '上屏 15 秒后返回轮播。固定仅在相框模式下生效。'));
  const list=browsing(),index=list.findIndex(it=>it.n===n);
  const multiple=list.length>1;
  show('ivprev',multiple);show('ivnext',multiple);
  show('ivIndex',multiple&&index>=0);
  text('ivIndex',(index+1)+' / '+list.length);
  detailControls();
}
function releaseDetail(){
  library.detail++;
  library.readingPhoto=false;
  clearTimeout(library.detailTimer);
  if(library.largeURL)URL.revokeObjectURL(library.largeURL);
  library.largeURL='';
}
function ivOpen(name) {
  if(!name)return;
  releaseDetail();library.view=name;
  const token=library.detail;
  const target=ui.tab==='home'?$('strip'):$('iwall');
  const tile=Array.from(target.children).find(b=>b.dataset.name===name);
  const small=tile?.querySelector('img')?.src;
  // 同名文件可能已保存新版本。图库展示卡上的照片，概览快照保留屏幕实际内容。
  $('ivi').src=small||imageURL(name);
  detailLabels();
  if(!$('imgv').open)$('imgv').showModal();
  if(!small&&tile)enqueueThumb(tile);
  // Use the already downloaded thumbnail immediately. Superseded network
  // responses cannot replace a different photo or a newly opened dialog.
  library.detailTimer=setTimeout(async function loadLarge(retry=true){
    if(token!==library.detail||!$('imgv').open||$('crop').open)return;
    try {
      const blob=await request(imageURL(name,true),{binary:true});
      if(token!==library.detail||!$('imgv').open)return;
      library.largeURL=URL.createObjectURL(blob);$('ivi').src=library.largeURL;
    } catch(e){
      if(token!==library.detail||!$('imgv').open)return;
      if(retry)library.detailTimer=setTimeout(()=>loadLarge(false),900);
      else text('ivhint',small?'大图暂时无法读取，正在显示缩略图。':'预览读取失败，请稍后重试');
    }
  },220);
}
async function editStoredPhoto(home=false) {
  const name=home?ui.state?.cur:library.view,token=library.detail,rev=ui.state?.rev;
  const active=()=>library.detail===token&&(home
    ? ui.tab==='home'&&ui.state?.cur===name&&ui.state?.rev===rev
    : $('imgv').open&&library.view===name);
  if(!name||!active()||library.readingPhoto||iBusy||cropItem||ui.offline)return;
  library.readingPhoto=true;
  if(home){$('editCurrent').disabled=true;text('editLabel','读取中')}
  else detailLabels();
  try {
    if(!REF)refLoad();
    const {file,tag}=await request('/api/photo?name='+encode(name),{photo:true},30000);
    if(!active())return;
    if(!/^"[a-f0-9]{32}"$/i.test(tag))throw new Error('缺少照片版本，请刷新页面后重试');
    const bm=await decodeFile(file);
    if(!active()||iBusy||cropItem){bm.close?.();return}
    if(bm.width!==800||bm.height!==480){
      bm.close?.();throw new Error('照片尺寸不符，需要 800 × 480 的 BMP');
    }
    openEditor({name,bm,tag,a:0.5,ck:1,cx:0,cy:0,tone:neutralTone});
  } catch(e) {
    if(active())toast(e.status===404?'照片已不存在，请刷新图库':
      e.status===422?'照片格式或大小不支持编辑':'无法读取原图，'+e.message);
  } finally {
    if(library.detail===token){
      library.readingPhoto=false;
      if(home)drawTimer();
      else if(active())detailLabels();
    }
    if(home)text('editLabel','编辑');
  }
}

async function savedPhoto(name,copy) {
  const token=library.detail;
  if(copy){library.recent.add(name);show('recent',true)}
  changed();
  if(activeGallery())await imgLs(0,true);
  else resetGallery();
  if($('imgv').open&&library.detail===token)ivOpen(name);
  toast(copy?'已另存副本，原图已保留':'修改已保存，下次显示时生效');
}
function ivStep(dir) {
  const list=browsing(),i=list.findIndex(x=>x.n===library.view);
  if(library.deleting||library.fixing||list.length<2)return;
  const next=i<0?(dir<0?list.length-1:0):(i+dir+list.length)%list.length;
  if(ui.tab==='home'&&Math.floor(next/QUICK)*QUICK!==library.offset){
    library.offset=Math.floor(next/QUICK)*QUICK;
    displayGallery();
  }
  ivOpen(list[next].n);
}
async function fixPhoto(name) {
  if(!name||!ui.state||ui.state.pending||ui.offline||iBusy||library.fixing||library.deleting)return;
  if(library.full&&library.ready&&name!==library.fix&&!library.items.some(it=>it.n===name)){
    toast('这张照片不在图库中，请重新选择');return;
  }
  const target=library.fix===name?'0':name;
  if(target!=='0'&&library.fix&&!await ask('更换固定照片？','之后的相框轮次将显示“'+name+'”。','更换'))return;
  const token=library.detail;
  library.fixing=true;drawTimer();
  const ok=await act('/api/fix?name='+encode(target),false);
  library.fixing=false;drawTimer();
  if(ok) {
    if($('imgv').open&&token===library.detail)$('imgv').close();
    toast(target==='0'?'已提交取消固定':'已提交固定，下次相框换图生效');
  }
}
async function deletePhoto() {
  const name=library.view;
  if(!name||library.deleting||iBusy||ui.offline||!await ask('从 SD 卡删除照片？','将永久删除“'+name+'”。'+(name===library.fix?'同时取消固定。':''),'删除照片',true))return;
  if(library.view!==name||!$('imgv').open||library.deleting)return;
  library.deleting=true;detailControls();
  const ok=await act('/api/del?name='+encode(name),false);
  library.deleting=false;detailControls();
  if(ok) {
    library.recent.delete(name);
    if(!library.recent.size) {
      show('recent',false);
      if(library.filter==='recent')setFilter('all');
    }
    $('imgv').close();toast('已删除照片');resetGallery();imgLs();
  }
}
async function ivPush() {
  if(!canStart()||!library.view)return;
  const name=library.view;
  const token=library.detail;
  if(await runScreen('/api/page?n=8&img='+encode(name),'正在准备照片')&&token===library.detail&&$('imgv').open)
    $('imgv').close();
}
