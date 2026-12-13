'use strict';
// Keep data and selection separate. Changing the active image only changes
// two markers; it must not queue another SD scan or re-download every tile.
const library={
  items:[], total:0,used:0,ready:false,full:false,filter:'all',offset:0,
  loading:false,ticket:0,retry:null,version:0,queue:[],worker:false,view:null,
  cur:'',fix:'',detail:0,largeURL:'',detailTimer:0
};
const QUICK=6;
const tileObserver=typeof IntersectionObserver==='undefined'?null:
  new IntersectionObserver(entries=>{
    for(const e of entries)if(e.isIntersecting) enqueueThumb(e.target);
  },{rootMargin:'220px'});
function activeGallery() {
  return ui.tab==='gallery'||(ui.tab==='home'&&ui.state?.mode===1);
}
function resetGallery() {
  library.ticket++;
  clearTimeout(library.retry);
  library.ready=library.loading=library.full=false;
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
  library.loading=false;
  clearTimeout(library.retry);
  library.queue=[];
  tileObserver?.disconnect();
  if(!activeGallery()||ui.offline||!ui.state)return;
  if(library.ready)displayGallery();
  if(!library.ready||ui.tab==='gallery')imgLs();
}
function galleryState(s,prev,reconnect) {
  const markers=library.cur!==(s.cur||'')||library.fix!==(s.fix||'');
  library.cur=s.cur||'';library.fix=s.fix||'';
  if($('imgv').open&&markers)detailLabels();
  if(!activeGallery())return;
  if(reconnect||s.mode!==prev?.mode) galleryRoute();
  else if(markers&&library.ready) {
    if(ui.tab==='home'||library.filter!=='all')displayGallery();
    else {
      for(const b of $('iwall').children)markTile(b);
      show('unpin',!!library.fix);
    }
  }
  if(!document.hidden)thumbStep();
}
async function imgLs(attempt=0) {
  if(!activeGallery()||ui.offline||iBusy)return;
  clearTimeout(library.retry);
  const ticket=++library.ticket;
  library.loading=true;
  if(!library.ready||ui.tab==='gallery')galleryNotice('正在读取图库…');
  try {
    let start=0,data;
    const items=[];
    do {
      data=await request('/api/img?start='+start);
      if(ticket!==library.ticket)return;
      if(!data.items) {
        galleryNotice(attempt<6?'SD 卡正忙，3 秒后自动重试…':'设备仍在忙，请稍后刷新图库');
        if(attempt<6) library.retry=setTimeout(()=>{
          if(ticket===library.ticket&&activeGallery())imgLs(attempt+1);
        },3000);
        return;
      }
      items.push(...data.items);
      if(!data.next||data.next<=start||ui.tab==='home')break;
      start=data.next;
    }while(true);
    const same=library.ready&&items.length===library.items.length&&
      items.every((x,i)=>x.n===library.items[i].n&&x.s===library.items[i].s);
    if(!same) {library.version++;library.offset=0}
    Object.assign(library,{items,total:data.n,used:data.used,ready:true,full:!data.next});
    displayGallery();
  } catch(e) {
    if(ticket===library.ticket)galleryNotice('读取图库失败，'+e.message);
  } finally {if(ticket===library.ticket)library.loading=false}
}
function photosForView() {
  if(ui.tab==='home') {
    const {items,offset,cur}=library;
    const list=items.slice(offset,offset+QUICK);
    if(!offset&&cur&&!list.some(x=>x.n===cur)) {
      const current=items.find(x=>x.n===cur);
      if(current){list.pop();list.unshift(current)}
    }
    return list;
  }
  const search=$('search').value.trim().toLowerCase();
  return library.items.filter(it=>(library.filter==='all'||it.n===library[library.filter])&&
    it.n.toLowerCase().includes(search));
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
    text('ist',list.length+' 张照片'+(list.length===library.total?' · '+size(library.used):' · 共 '+library.total+' 张'));
    show('unpin',!!library.fix);
    show('empty',!list.length);
    if(!list.length){
      text('emptyTitle',library.total?'没有符合条件的照片':'图库里还没有照片');
      text('emptyAction',library.total?'查看全部':'上传照片');
    }
  } else {
    show('quickCount',true);text('quickCount',library.total);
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
    if(tileObserver)tileObserver.observe(b);else enqueueThumb(b);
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
      if($('imgv').open)break;
      const tile=library.queue.shift();
      if(!tile.isConnected||tile.closest('.view').hidden||tile.querySelector('img'))continue;
      tile.dataset.loading='1';
      const frame=tile.firstElementChild;
      const img=new Image();img.alt='';
      for(let attempt=0;attempt<2;attempt++){
        if(!tile.isConnected||tile.closest('.view').hidden)break;
        img.src=imageURL(tile.dataset.name)+'&try='+attempt;
        try {
          await img.decode();
          if(tile.isConnected)frame.replaceChildren(img);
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

function detailLabels() {
  const n=library.view,fix=n===library.fix,cur=n===library.cur;
  text('ivn',n);$('ivn').title=n;
  text('ivfix',fix?'取消固定':'固定这张');
  text('ivpush',cur?'重新上屏':'立即上屏');
  text('ivhint',(cur?'当前画面 · ':'')+(ui.state.mode?
    (fix?'每轮都会显示这张照片。':'上屏只显示一次。固定后，每轮都会显示这张照片。'):
    '上屏后停留 15 秒，再返回轮播。固定仅对相框模式生效。'));
  $('ivpush').disabled=inProgress()||ui.offline||iBusy;
}
function releaseDetail(){
  library.detail++;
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
  const inShot=library.cur===name && ui.lastShot===ui.state.rev && currentShotURL;
  $('ivi').src=inShot||small||imageURL(name);
  if(!small&&tile)enqueueThumb(tile);
  detailLabels();
  const multiple=photosForView().length>1;
  show('ivprev',multiple);show('ivnext',multiple);
  if(!$('imgv').open)$('imgv').showModal();
  // Use the already downloaded thumbnail immediately. Superseded network
  // responses cannot replace a different photo or a newly opened dialog.
  if(!inShot) library.detailTimer=setTimeout(async()=>{
    try {
      const blob=await request(imageURL(name,true),{binary:true});
      if(token!==library.detail||!$('imgv').open)return;
      library.largeURL=URL.createObjectURL(blob);$('ivi').src=library.largeURL;
    } catch(e){if(token===library.detail&&!small)text('ivhint','预览读取失败，请稍后重试')}
  },220);
}
function ivStep(dir) {
  const list=photosForView(),i=list.findIndex(x=>x.n===library.view);
  if(list.length)ivOpen(list[(i+dir+list.length)%list.length].n);
}
async function fixPhoto(name) {
  if(!name||ui.state.pending)return;
  const target=library.fix===name?'0':name;
  if(target!=='0'&&library.fix&&!await ask('更换固定照片？','之后的相框轮次将显示“'+name+'”。','更换'))return;
  $('ivfix').disabled=true;
  const ok=await act('/api/fix?name='+encode(target),false);
  $('ivfix').disabled=false;
  if(ok) {
    $('imgv').close();
    toast(target==='0'?'已提交取消固定':'已提交固定，下次换图生效');
  }
}
async function deletePhoto() {
  const name=library.view;
  if(!name||!await ask('从 SD 卡删除照片？','将永久删除“'+name+'”。'+(name===library.fix?'同时取消固定。':''),'删除照片',true))return;
  $('ivdel').disabled=true;
  const ok=await act('/api/del?name='+encode(name),false);
  $('ivdel').disabled=false;
  if(ok) {
    $('imgv').close();toast('已删除照片');resetGallery();imgLs();
  }
}
async function ivPush() {
  if(!canStart()||!library.view)return;
  const name=library.view;
  $('imgv').close();
  await runScreen('/api/page?n=8&img='+encode(name),'正在准备照片');
}
