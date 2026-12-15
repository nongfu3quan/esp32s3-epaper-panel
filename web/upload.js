'use strict';
// 上传：本机裁切、灰度、打包成 800×480 的 8 位 BMP，设备只收成品。
// 20 档反射率表由设备下发（/api/ref）：取不到就不让传，免得预览和屏上不是一回事。
let REF=null,SHDW=1.2,PM=0,IMGS=[],iBusy=false;
let cropItem=null,cropK=1,cropX=0,cropY=0,grayPreview=false;
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const pad2=n=>String(n).padStart(2,'0');
const slug=s=>s.replace(/\.[^.]+$/,'').replace(/[^A-Za-z0-9_-]/g,'').substring(0,20)||'img';

function refLoad() {
  request('/api/ref').then(o=>{
    if(!o?.ref||o.ref.length<2)return;
    REF=o.ref;if(o.shadow)SHDW=o.shadow;PM=o.pm?1:0;
    for(const it of IMGS)if(it.g&&!it.pv)it.pv=iPrev({g:it.g,...iStat(it.g)});
    renderQueue();
  }).catch(()=>{});
}
// 与固件 imgLoad 相同的 2%/99% 分位拉伸，再按档位中值映射到反射率
function iLut(lo,hi) {
  if(!REF)return null;
  const n=REF.length-1,cut=[],lut=new Uint8Array(256);
  for(let i=0;i<n;i++)cut.push((REF[i]+REF[i+1])/2);
  for(let v=0;v<256;v++) {
    let L=(v-lo)/Math.max(1,hi-lo);
    if(L<0)L=0;if(L>1)L=1;
    if(SHDW>1&&L<0.5)L=0.5*Math.pow(L/0.5,SHDW);
    if(PM)L=REF[0]+(REF[n]-REF[0])*L;   // 与固件 IMG_PAPER_MATCH 同一口径
    let lv=0;
    for(let i=0;i<n;i++)if(L>=cut[i])lv=i+1;
    lut[v]=Math.round(REF[lv]*255);
  }
  return lut;
}
function iStat(g) {
  const h=new Uint32Array(256),total=g.length;
  let c=0,lo=0,hi=255,got=false;
  for(let i=0;i<total;i++)h[g[i]]++;
  const low=(total*2/100)|0,high=(total*99/100)|0;
  for(let i=0;i<256;i++) {
    c+=h[i];
    if(!got&&c>=low){lo=i;got=true}
    if(c>=high){hi=i;break}
  }
  if(hi<=lo){lo=0;hi=255}
  return {lo,hi};
}
// 初始裁切：短边铺满 800×480，按锚点决定多余的那一边靠哪
function iFit(it) {
  const k=Math.max(800/it.bm.width,480/it.bm.height);
  it.ck=k;
  it.cx=(800-it.bm.width*k)/2;
  it.cy=(480-it.bm.height*k)*(it.ay==null?it.a:it.ay);
}
function iCrop(it) {
  const c=document.createElement('canvas');c.width=800;c.height=480;
  const x=c.getContext('2d',{willReadFrequently:true});
  x.fillStyle='#fff';x.fillRect(0,0,800,480);
  x.drawImage(it.bm,it.cx,it.cy,it.bm.width*it.ck,it.bm.height*it.ck);
  const d=x.getImageData(0,0,800,480).data,g=new Uint8Array(384000);
  for(let i=0,v=0;i<d.length;i+=4)g[v++]=(d[i]*30+d[i+1]*59+d[i+2]*11)/100|0;
  const st=iStat(g);
  return {g,lo:st.lo,hi:st.hi};
}
function iPrev(cv) {
  const lut=iLut(cv.lo,cv.hi);
  if(!lut)return '';
  const c=document.createElement('canvas');c.width=800;c.height=480;
  const x=c.getContext('2d'),im=x.createImageData(800,480),d=im.data;
  for(let i=0;i<384000;i++){const y=lut[cv.g[i]];d[i*4]=y;d[i*4+1]=y;d[i*4+2]=y;d[i*4+3]=255}
  x.putImageData(im,0,0);
  const s=document.createElement('canvas');s.width=200;s.height=120;
  s.getContext('2d').drawImage(c,0,0,200,120);
  return s.toDataURL('image/png');
}
// 1078 字节头 + 800×480 索引色，行序自下而上，与固件 imgLoad 一致
function iBmp(g) {
  const size=1078+384000,b=new Uint8Array(size);
  let o=0;
  const u8=v=>{b[o++]=v&255};
  const u16=v=>{b[o++]=v&255;b[o++]=(v>>8)&255};
  const u32=v=>{b[o++]=v&255;b[o++]=(v>>8)&255;b[o++]=(v>>16)&255;b[o++]=(v>>24)&255};
  u8(66);u8(77);u32(size);u16(0);u16(0);u32(1078);
  u32(40);u32(800);u32(480);u16(1);u16(8);u32(0);u32(384000);u32(2835);u32(2835);u32(256);u32(256);
  for(let i=0;i<256;i++){b[o++]=i;b[o++]=i;b[o++]=i;b[o++]=0}
  for(let y=479;y>=0;y--){const r=y*800;for(let x=0;x<800;x++)b[o++]=g[r+x]}
  return b;
}
function freeItem(it) {
  it.bm?.close?.();
  it.bm=null;
}
function updateItem(it) {
  const cv=iCrop(it);
  it.g=cv.g;it.pv=iPrev(cv);it.ok=0;it.error='';
}
function renderQueue() {
  const box=$('ilist');
  box.replaceChildren();
  IMGS.forEach((it,i)=>{
    const row=element('div','queueItem');
    if(it.pv) {
      const preview=button('','thumbEdit',()=>iEdit(i));
      preview.setAttribute('aria-label','裁切 '+it.name);
      preview.disabled=iBusy;
      const im=element('img');im.src=it.pv;im.alt='';
      preview.append(im);row.append(preview);
    } else row.append(element('span','blank'));
    const info=element('div'),title=element('div','ell',pad2(i+1)+'. '+it.name);
    title.title=it.name;
    const label=it.ok?'已上传':it.error||(!it.g?'正在解码…':it.pv?'待上传 · 376 KB':'等待灰阶参数');
    info.append(title,element('div',it.error?'hint error':'hint',label));
    const tools=element('div','row');
    const edit=button('裁切','link',()=>iEdit(i)),remove=button('移除','link',()=>iDrop(i));
    edit.disabled=iBusy||!it.g||!!it.editing;
    remove.disabled=iBusy;
    tools.append(edit,remove);info.append(tools);row.append(info);box.append(row);
  });
  if(!IMGS.length)box.append(element('p','hint','还没有选照片'));
  text('icnt',IMGS.length+' 张');
  $('uploadAll').disabled=!IMGS.length||iBusy||IMGS.some(it=>!it.g||it.editing);
  $('clearQueue').disabled=!IMGS.length||iBusy;
  $('hideUpload').disabled=$('choose').disabled=iBusy;
  show('clearQueue',!iBusy);show('stopUpload',iBusy);
  text('uploadAll',iBusy?'正在上传…':IMGS.some(it=>it.error)?'重试上传':'开始上传');
}
function iDrop(i) {
  if(iBusy||i<0||i>=IMGS.length)return;
  freeItem(IMGS[i]);IMGS.splice(i,1);renderQueue();
  if(!IMGS.length)text('ilab','选择照片后可先调整裁切，再上传。');
}
function iClear() {
  if(iBusy)return;
  for(const it of IMGS)freeItem(it);
  IMGS=[];renderQueue();show('uploadMeter',false);text('ilab','上传队列已清空');
}
// Decode one full-size photo at a time. Retain only the File, screen-size
// grayscale data and a small preview, reopening the File for manual cropping.
let decodeQueue=Promise.resolve();
async function decodeFile(file) {
  if(typeof createImageBitmap==='function') {
    try {return await createImageBitmap(file)}catch{}
  }
  const url=URL.createObjectURL(file),img=new Image();
  try {
    img.src=url;await img.decode();
    return img;
  } finally {URL.revokeObjectURL(url)}
}
function addFiles(files,anchor) {
  if(iBusy)return;
  const list=Array.from(files||[]);
  if(!list.length)return;
  show('uploadMeter',false);
  for(const file of list){
    const it={file,name:file.name||'photo',a:anchor,ok:0};
    IMGS.push(it);
    decodeQueue=decodeQueue.then(async()=>{
      if(!IMGS.includes(it))return;
      try {
        it.bm=await decodeFile(file);
        if(!IMGS.includes(it))return;
        iFit(it);updateItem(it);
      } catch {
        iDrop(IMGS.indexOf(it));toast('无法读取照片 '+it.name);
      } finally {
        freeItem(it);renderQueue();
      }
    });
  }
  renderQueue();
  text('ilab','可逐张裁切。重名时自动改名，原照片会保留。');
}
// ---- 裁切器：拖动平移、滚轮或按钮缩放，框内就是上屏的 800×480
function cdraw() {
  const cv=$('cvc'),item=cropItem;
  if(!item)return;
  const x=cv.getContext('2d',{willReadFrequently:true});
  x.setTransform(1,0,0,1,0,0);
  x.fillStyle='#fff';x.fillRect(0,0,800,480);
  x.save();x.beginPath();x.rect(0,0,800,480);x.clip();
  x.drawImage(item.bm,cropX,cropY,item.bm.width*cropK,item.bm.height*cropK);
  x.restore();
  if(grayPreview&&REF) {
    const im=x.getImageData(0,0,800,480),d=im.data;
    const g=new Uint8Array(384000);
    for(let i=0;i<g.length;i++)g[i]=(d[4*i]*30+d[4*i+1]*59+d[4*i+2]*11)/100|0;
    const {lo,hi}=iStat(g),lut=iLut(lo,hi);
    for(let i=0;i<g.length;i++)d[i*4]=d[i*4+1]=d[i*4+2]=lut[g[i]];
    x.putImageData(im,0,0);
  }
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  text('czoomv',(cropK/base).toFixed(2)+'×');
  text('cropname',item.name);
}
async function iEdit(i) {
  const it=IMGS[i];
  if(iBusy||cropItem||!it?.g||it.editing)return;
  it.editing=true;
  try {
    const bm=await decodeFile(it.file);
    if(!IMGS.includes(it)||cropItem||ui.tab!=='gallery'||$('uploadBox').hidden){bm.close?.();return}
    it.bm=bm;cropItem=it;grayPreview=false;
    pressed($('grayPreview'),false);
    cropK=it.ck;cropX=it.cx;cropY=it.cy;
    $('crop').showModal();cdraw();
  }catch(e){toast('无法打开照片，请重新选择')}
  finally{it.editing=false;renderQueue()}
}
function czoomAt(f,mx,my) {
  const item=cropItem;
  if(!item)return;
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  const k2=Math.min(base*12,Math.max(base*0.12,cropK*f));
  if(k2===cropK){cdraw();return}
  cropX=mx-(mx-cropX)*(k2/cropK);
  cropY=my-(my-cropY)*(k2/cropK);
  cropK=k2;cdraw();
}
const czoom=f=>czoomAt(f,400,240);
function cfit(mode) {
  const item=cropItem;
  if(!item)return;
  const k=mode==='fill'?Math.max(800/item.bm.width,480/item.bm.height)
    :Math.min(800/item.bm.width,480/item.bm.height);
  cropK=k;
  cropX=(800-item.bm.width*k)/2;
  cropY=(480-item.bm.height*k)/2;
  cdraw();
}
function creset() {
  const item=cropItem;
  if(!item)return;
  const initial={...item};
  iFit(initial);cropK=initial.ck;cropX=initial.cx;cropY=initial.cy;cdraw();
}
function cok() {
  const item=cropItem;
  if(!item)return;
  item.ck=cropK;item.cx=cropX;item.cy=cropY;
  updateItem(item);
  renderQueue();
  $('crop').close();
  toast('裁切已应用');
}
// X-Create-Only also covers two clients adding the same file concurrently.
// The ESP32 sanitizes the ASCII stem at 28 bytes, so reserve room for a suffix.
function freeName(stem,taken) {
  let index=1;
  for(;;) {
    const suffix=index===1?'':'_'+index;
    const name=stem.slice(0,28-suffix.length)+suffix+'.bmp';
    if(!taken.has(name.toLowerCase()))return name;
    index++;
  }
}
let stopRequested=false;
async function putItem(it,index,taken) {
  const stem=pad2(index+1)+'_'+slug(it.name);
  const body=new Blob([iBmp(it.g)],{type:'application/octet-stream'});
  let conflicts=0,retries=0;
  while(!stopRequested){
    const name=freeName(stem,taken);
    try {
      await request('/api/put',{method:'POST',message:true,headers:{
        'Content-Type':'application/octet-stream','X-Name':name,'X-Create-Only':'1'
      },body},45000);
      taken.add(name.toLowerCase());it.ok=1;it.target=name;
      return;
    } catch(e) {
      if(e.status===409&&conflicts++<8) {
        taken.add(name.toLowerCase());continue;
      }
      if(e.status===503&&retries++<3) {
        text('ilab','设备正忙，3 秒后重试 '+it.name);await wait(3000);continue;
      }
      // A timeout can occur after the file was written. Avoid a second
      // automatic POST when the outcome of the original request is unknown.
      it.error=e.status?e.message:'无法确认上传结果，请先检查图库';
      return;
    }
  }
}
async function uploadAll() {
  if(iBusy||!IMGS.length||IMGS.some(it=>!it.g||it.editing))return;
  if(!REF){toast('正在读取灰阶参数，请稍后重试');refLoad();return}
  if(ui.offline){toast('设备未连接');return}
  iBusy=true;stopRequested=false;renderQueue();drawTimer();
  $('stopUpload').disabled=false;
  const total=IMGS.length,taken=new Set(library.items.map(it=>it.n.toLowerCase()));
  show('uploadMeter',true);progress('uploadMeter',0);
  try {
    for(let i=0;i<total&&!stopRequested;i++){
      const it=IMGS[i];
      it.error='';
      text('ilab','正在上传 '+(i+1)+' / '+total+' · '+it.name);
      await putItem(it,i,taken);
      progress('uploadMeter',(i+1)/total);renderQueue();
    }
  } finally {
    const ok=IMGS.filter(it=>it.ok);
    IMGS=IMGS.filter(it=>!it.ok);
    iBusy=false;
    const message='已上传 '+ok.length+' / '+total+' 张'+(IMGS.length?'，剩余 '+IMGS.length+' 张保留在队列中':'');
    text('ilab',message);toast(message);
    renderQueue();drawTimer();
    if(ok.length){
      library.recent=new Set(ok.map(it=>it.target));
      show('recent',true);
    }
    if(!IMGS.length&&ok.length) {
      show('uploadBox',false);
      $('search').value='';library.filter='recent';
      for(const b of all('[data-filter]'))pressed(b,b.dataset.filter==='recent');
      if(ui.tab==='gallery')window.scrollTo(0,0);
    }
    if(activeGallery())imgLs(0,true);
    else resetGallery();
    poll();
  }
}
function openUpload() {
  if(ui.tab!=='gallery')navigate('gallery');
  show('uploadBox',true);
  if(!REF)refLoad();
  window.scrollTo(0,0);
}
function bindUpload() {
  for(const b of all('[data-upload]'))b.addEventListener('click',openUpload);
  on('choose','click',()=>$('ifile').click());
  on('ifile','change',e=>{
    if(iBusy){toast('请等待上传完成');e.target.value='';return}
    addFiles(e.target.files,Number($('ianch').value));
    e.target.value='';
  });
  on('hideUpload','click',()=>show('uploadBox',false));
  click('uploadAll',uploadAll);
  click('stopUpload',()=>{
    stopRequested=true;$('stopUpload').disabled=true;
    text('ilab','当前照片处理完后停止');
  });
  click('grayPreview',()=>{
    if(!REF){toast('正在读取灰阶参数');refLoad();return}
    grayPreview=!grayPreview;
    pressed($('grayPreview'),grayPreview);cdraw();
  });
  click('clearQueue',iClear);
  click('less',()=>czoom(1/1.2));
  click('more',()=>czoom(1.2));
  click('fill',()=>cfit('fill'));
  click('whole',()=>cfit('whole'));
  click('resetCrop',creset);
  click('cropOK',cok);
  const box=$('uploadBox');
  box.addEventListener('dragover',e=>{e.preventDefault();$('choose').classList.add('over')});
  box.addEventListener('dragleave',()=>$('choose').classList.remove('over'));
  box.addEventListener('drop',e=>{
    e.preventDefault();$('choose').classList.remove('over');
    if(iBusy){toast('请等待上传完成');return}
    addFiles(e.dataTransfer?.files,Number($('ianch').value));
  });
  const cv=$('cvc');
  // Capture each touch separately so lifting one finger resumes panning
  // from the current position, without a jump.
  const touches=new Map();
  function point(e){
    const r=cv.getBoundingClientRect();
    return {x:(e.clientX-r.left)*800/r.width,y:(e.clientY-r.top)*480/r.height};
  }
  function gesture(){
    const [a,b]=touches.values();
    if(!b)return a;
    return {x:(a.x+b.x)/2,y:(a.y+b.y)/2,d:Math.max(1,Math.hypot(a.x-b.x,a.y-b.y))};
  }
  cv.addEventListener('pointerdown',e=>{
    if(!cropItem||touches.size>=2)return;
    touches.set(e.pointerId,point(e));
    try{cv.setPointerCapture(e.pointerId)}catch{}
  });
  cv.addEventListener('pointermove',e=>{
    if(!touches.has(e.pointerId)||!cropItem)return;
    const old=gesture();
    touches.set(e.pointerId,point(e));
    const cur=gesture();
    cropX+=cur.x-old.x;cropY+=cur.y-old.y;
    if(cur.d)czoomAt(cur.d/old.d,cur.x,cur.y);
    else cdraw();
  });
  for(const type of ['pointerup','pointercancel','lostpointercapture'])
    cv.addEventListener(type,e=>touches.delete(e.pointerId));
  cv.addEventListener('wheel',e=>{
    if(!cropItem)return;
    e.preventDefault();
    const r=cv.getBoundingClientRect();
    czoomAt(e.deltaY<0?1.15:1/1.15,(e.clientX-r.left)*800/Math.max(1,r.width),(e.clientY-r.top)*480/Math.max(1,r.height));
  },{passive:false});
  cv.addEventListener('keydown',e=>{
    if(!cropItem)return;
    const step=e.shiftKey?40:12;
    if(e.key==='ArrowLeft')cropX+=step;
    else if(e.key==='ArrowRight')cropX-=step;
    else if(e.key==='ArrowUp')cropY+=step;
    else if(e.key==='ArrowDown')cropY-=step;
    else return;
    e.preventDefault();cdraw();
  });
  $('crop').addEventListener('close',()=>{
    if(cropItem)freeItem(cropItem);
    cropItem=null;touches.clear();
  });
  renderQueue();
}
