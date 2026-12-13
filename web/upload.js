'use strict';
// 上传：本机裁切、灰度、打包成 800×480 的 8 位 BMP，设备只收成品。
// 20 档反射率表由设备下发（/api/ref）：取不到就不让传，免得预览和屏上不是一回事。
let REF=null,SHDW=1.2,IMGS=[],iBusy=false;
let cropItem=null,cropK=1,cropX=0,cropY=0,cropDrag=null;
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const pad2=n=>String(n).padStart(2,'0');
const slug=s=>s.replace(/\.[^.]+$/,'').replace(/[^A-Za-z0-9_-]/g,'').substring(0,20)||'img';

function refLoad() {
  request('/api/ref').then(o=>{
    if(!o?.ref||o.ref.length<2)return;
    REF=o.ref;if(o.shadow)SHDW=o.shadow;
    for(const it of IMGS)if(it.g&&!it.pv)updateItem(it);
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
function freeItem(it){if(it.bm&&it.bm.close)it.bm.close()}
function updateItem(it) {
  if(!it.bm){renderQueue();return}
  if(!it.ck)iFit(it);
  const cv=iCrop(it);
  it.g=cv.g;it.pv=iPrev(cv);it.ok=0;
  renderQueue();
}
function renderQueue() {
  const box=$('ilist');
  box.replaceChildren();
  IMGS.forEach((it,i)=>{
    const row=element('div','queueItem');
    if(it.pv) {
      const im=document.createElement('img');im.src=it.pv;im.alt='';
      row.append(im);
    } else row.append(element('span','blank'));
    const info=element('div');
    info.append(element('div','ell',pad2(i+1)+'. '+it.name));
    info.append(element('div','hint',(it.ok?'已上传':'待上传')+(it.ck?' · '+it.ck.toFixed(2)+'×':'')+(it.g?' · '+size(1078+384000):'')));
    const tools=element('div','row');
    tools.append(button('裁切','link',()=>iEdit(i)),button('移除','link',()=>iDrop(i)));
    info.append(tools);
    row.append(info);
    box.append(row);
  });
  if(!IMGS.length)box.append(element('p','hint','还没有选照片'));
  text('icnt',IMGS.length+' 张');
  $('uploadAll').disabled=!IMGS.length||iBusy;
  $('clearQueue').disabled=!IMGS.length||iBusy;
}
function iDrop(i) {
  if(iBusy){toast('正在上传，等它跑完');return}
  if(i<0||i>=IMGS.length)return;
  freeItem(IMGS[i]);IMGS.splice(i,1);renderQueue();
}
function iClear() {
  if(iBusy)return;
  for(const it of IMGS)freeItem(it);
  IMGS=[];renderQueue();progress('uploadMeter',0);text('ilab','队列已清空');
}
function addFiles(files,anchor) {
  const list=Array.from(files||[]);
  if(!list.length)return;
  for(const f of list) {
    const it={name:f.name||'photo',a:anchor,ok:0};
    IMGS.push(it);
    const shown=()=>typeof createImageBitmap==='function'
      ?createImageBitmap(f).catch(()=>decodeWithImage(f))
      :decodeWithImage(f);
    shown().then(bm=>{
      if(IMGS.indexOf(it)<0){if(bm.close)bm.close();return}
      it.bm=bm;iFit(it);updateItem(it);
    }).catch(()=>{toast('解码失败：'+it.name);iDrop(IMGS.indexOf(it))});
    renderQueue();
  }
  text('ilab','已加入 '+list.length+' 张，检查缩略图后可上传');
}
// 老浏览器没有 createImageBitmap：解码到离屏画布，宽高和 drawImage 都能直接用
function decodeWithImage(file) {
  return new Promise((resolve,reject)=>{
    const url=URL.createObjectURL(file),img=new Image();
    img.onload=()=>{
      URL.revokeObjectURL(url);
      const c=document.createElement('canvas');
      c.width=img.naturalWidth||img.width;c.height=img.naturalHeight||img.height;
      c.getContext('2d').drawImage(img,0,0);
      resolve({width:c.width,height:c.height,close(){c.width=c.height=0}});
    };
    img.onerror=()=>{URL.revokeObjectURL(url);reject(new Error('decode'))};
    img.src=url;
  });
}
// ---- 裁切器：拖动平移、滚轮或按钮缩放，框内就是上屏的 800×480
function cdraw() {
  const cv=$('cvc'),item=cropItem;
  if(!item)return;
  const x=cv.getContext('2d');
  x.setTransform(1,0,0,1,0,0);
  x.fillStyle='#fff';x.fillRect(0,0,800,480);
  x.save();x.beginPath();x.rect(0,0,800,480);x.clip();
  x.drawImage(item.bm,cropX,cropY,item.bm.width*cropK,item.bm.height*cropK);
  x.restore();
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  text('czoomv',(cropK/base).toFixed(2)+'×');
  text('cropname',item.name);
}
function iEdit(i) {
  if(iBusy){toast('正在上传，等它跑完');return}
  const it=IMGS[i];
  if(!it)return;
  if(!it.bm){toast('还在解码，等一下');return}
  cropItem=it;
  if(!it.ck)iFit(it);
  cropK=it.ck;cropX=it.cx;cropY=it.cy;
  if(!$('crop').open)$('crop').showModal();
  cdraw();
}
function czoomAt(f,mx,my) {
  const item=cropItem;
  if(!item)return;
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  const k2=Math.min(base*12,Math.max(base*0.12,cropK*f));
  if(k2===cropK)return;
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
  iFit(item);cropK=item.ck;cropX=item.cx;cropY=item.cy;cdraw();
}
function cok() {
  const item=cropItem;
  if(!item)return;
  item.ck=cropK;item.cx=cropX;item.cy=cropY;
  const cv=iCrop(item);
  item.g=cv.g;item.pv=iPrev(cv);item.ok=0;
  renderQueue();
  $('crop').close();
  toast('裁切已应用，记得上传');
}
async function uploadAll() {
  if(iBusy){toast('正在上传，等它跑完');return}
  if(!IMGS.length){toast('先选照片');return}
  if(!REF){toast('灰阶参数加载中，请稍后重试');refLoad();return}
  if(ui.offline){toast('设备未连接');return}
  iBusy=true;renderQueue();
  show('uploadMeter',true);progress('uploadMeter',0);
  let first=0;
  for(let i=0;i<IMGS.length;i++) {
    const it=IMGS[i];
    if(!it.g)continue;
    if(!first)first=i+1;
    text('ilab','上传 '+(i+1)+' / '+IMGS.length+' · '+it.name);
    progress('uploadMeter',i/IMGS.length);
    const name=it.target||(it.target=(pad2(i+1)+'_'+slug(it.name)+'.bmp').substring(0,63));
    let attempt=0;
    while(true) {
      try {
        const body=new Blob([iBmp(it.g)],{type:'application/octet-stream'});
        const response=await fetch('/api/put',{method:'POST',headers:{'Content-Type':'application/octet-stream','X-Name':name},body});
        if(response.ok){it.ok=1;break}
        if(response.status===409||response.status===503) {
          if(++attempt>8){toast('设备一直忙，已跳过 '+it.name);break}
          text('ilab','设备忙，15 秒后重试…');
          await wait(15000);
          continue;
        }
        toast('失败 '+response.status+'：'+(await response.text()).slice(0,60));
        break;
      } catch(e) {
        if(++attempt>3){toast('网络中断，已跳过 '+it.name);break}
        text('ilab','网络中断，2 秒后重试…');
        await wait(2000);
      }
    }
    renderQueue();
  }
  progress('uploadMeter',1);
  const failed=IMGS.filter(it=>!it.ok);
  iBusy=false;
  text('ilab',failed.length?('还有 '+failed.length+' 张没成功，可留在队列里重试'):'全部完成');
  toast(failed.length?('传完，还有 '+failed.length+' 张没成功'):('已上传 '+first+' 张'));
  for(const it of IMGS)if(it.ok)freeItem(it);
  IMGS=failed;
  renderQueue();
  resetGallery();imgLs();
}
function openUpload() {
  if(ui.tab!=='gallery')navigate('gallery');
  show('uploadBox',true);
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
  cv.addEventListener('pointerdown',e=>{
    if(!cropItem)return;
    cropDrag={x:e.clientX,y:e.clientY,cx:cropX,cy:cropY};
    try{cv.setPointerCapture(e.pointerId)}catch(_){}
  });
  cv.addEventListener('pointermove',e=>{
    if(!cropDrag||!cropItem)return;
    const r=cv.getBoundingClientRect(),s=800/Math.max(1,r.width);
    cropX=cropDrag.cx+(e.clientX-cropDrag.x)*s;
    cropY=cropDrag.cy+(e.clientY-cropDrag.y)*s;
    cdraw();
  });
  const release=()=>{cropDrag=null};
  cv.addEventListener('pointerup',release);
  cv.addEventListener('pointercancel',release);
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
  $('crop').addEventListener('close',()=>{cropItem=null;cropDrag=null});
  renderQueue();
}
