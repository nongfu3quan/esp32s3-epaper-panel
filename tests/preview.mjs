// Local-only ESP32 simulator for layout, uploads, and destructive controls.
// All changes live in this process. No device, credentials or SD card required.
import {createServer} from 'node:http';
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {gzipSync} from 'node:zlib';
import {page} from '../tools/pack-web.mjs';

const lev=readFileSync(new URL('../GDEY075Z08_Standalone/levels75.h',import.meta.url),'utf8');
const mode=+(lev.match(/IMG_MAP_MODE (\d+)/)||[0,0])[1];
const ref=lev.match(new RegExp((mode===2?'IMG_REF_MEAS':'IMG_REF')+'\\[\\d+\\] = \\{([^}]+)\\}'))[1]
  .split(',').map(parseFloat);
const base='http://127.0.0.1:18753';
const start=Date.now();
const list=['山间晨雾','北方的湖','黄昏','远山','日出','雨后','长风','天空','秋天','松林','海面','山谷'];
const names=Array.from({length:26},(_,i)=>(i+1).toString().padStart(2,'0')+'_'+list[i%list.length]+'.bmp');
let wifiReady=0;
const data={firmware:'模拟设备',mode:1,page:7,cur:names[0],fix:'',turn:200,ieve:300,rev:9,gver:0,led:'auto',bright:55,
  rssi:-42,pm:63,seq:'0,1,2,3,4,5',ssid:'Studio Wi-Fi',city:'秦皇岛',pay:15,cdn:'旅行',cdd:'2028-05-01',
  ip:'192.168.1.75',free:155172,sdu:131203072,sdt:31260147712,live:false,pending:false,fl:0,save:1};
let change=null,seen=Date.now()-55000;
function queue(photo,page=7) {
  change={photo,page,start:Date.now()};
  setTimeout(()=>{data.cur=photo;data.page=page;data.rev++;seen=Date.now();change=null},5500);
}
const next=()=>names[(names.indexOf(data.cur)+1)%names.length]||'';
function illustration(index,w,h) {
  const n=Math.max(0,index)%12;
  let svg='<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 400 240" width="'+w+'" height="'+h+'">'+
    '<defs><linearGradient id="sky" x2="0" y2="1"><stop stop-color="#90918c"/><stop offset="1" stop-color="#fdfcf1"/></linearGradient></defs>'+
    '<rect width="400" height="240" fill="url(#sky)"/><circle fill="#f7f6ed" cx="'+(256-13*n)+'" cy="'+(83+13*Math.sin(n))+'" r="34"/>';
  for(let i=0;i<5;i++){
    const c=175-i*36;
    let path='M0 240';
    for(let x=0;x<=400;x+=2){
      const y=114+i*25+24*Math.sin(.019*x+i*4+n)+11*Math.sin(.041*x+i+n)+3*Math.cos(.15*x+i)+1.5*Math.sin(x*1.2+n);
      path+=' L'+x+' '+y.toFixed(1);
    }
    svg+='<path fill="rgb('+c+','+c+','+c+')" d="'+path+' L400 240Z"/>';
  }
  return svg+'</svg>';
}
const uploads=new Map();
const photoSource=n=>uploads.get(n)||illustration(names.indexOf(n),800,480);
const photoTag=bytes=>'"'+createHash('md5').update(bytes).digest('hex')+'"';
const server=createServer(async(req,res)=>{
  const url=new URL(req.url,base),path=url.pathname;
  const field=k=>url.searchParams.get(k);
  const send=(type,body,status=200,headers={})=>{
    res.writeHead(status,{'Content-Type':type,'Cache-Control':'no-store',...headers});
    res.end(body);
  };
  const json=v=>send('application/json',JSON.stringify(v));
  const ok=()=>send('text/plain; charset=utf-8','已提交');
  if(req.headers.host!==new URL(base).host)return send('text/plain','Bad host',400);
  if(path==='/'||path==='/setup'){
    const html=page().replace('选择 2.4 GHz 网络。','本机模拟，请勿输入真实密码。选择 2.4 GHz 网络。');
    return send('text/html; charset=utf-8',gzipSync(html),200,{'Content-Encoding':'gzip'});
  }
  if(path==='/api/ref')return json({ref,shadow:1.2,mode:2,pm:0});
  if(path==='/api/photo'&&req.method==='GET'){
    const name=field('name');
    if(!names.includes(name))return send('text/plain','removed',404);
    const source=photoSource(name);
    return send(uploads.has(name)?'image/bmp':'image/svg+xml',source,200,{ETag:photoTag(source)});
  }
  if(path==='/api/state') {
    const t=Date.now(),delta=change?t-change.start:0;
    return json({...data,up:8543+Math.floor((t-start)/1000),busy:!!change,
      stage:change?(delta<1800?2:Math.min(22,3+Math.floor((delta-1800)/185))):0,
      left:Math.max(0,(data.mode?data.ieve:data.turn)-Math.floor((t-seen)/1000))});
  }
  if(path==='/api/shot'||path==='/api/thumb') {
    const large=path==='/api/shot'||!!field('large');
    const n=field('name')||data.cur;
    if(uploads.has(n))return send('image/bmp',uploads.get(n));
    return send('image/svg+xml',illustration(names.indexOf(n),large?400:160,large?240:96));
  }
  if(path==='/api/img') {
    const offset=Number(field('start'));
    return json({cur:data.cur,fix:data.fix,used:names.length*385078,n:names.length,gver:data.gver,
      items:names.slice(offset,offset+40).map(n=>({n,s:385078})),next:offset+40<names.length?offset+40:null});
  }
  if(path==='/api/fs')return json({total:data.sdt,used:data.sdu,items:[
    {n:'/config.json',s:340},{n:'/fonts',s:48777516,c:3},{n:'/img',s:names.length*385078,c:names.length},
    {n:'/quotes',c:7,s:12366},{n:'/boot.log',s:127421}]});
  if(path==='/api/wifi/scan')return json([{ssid:'Studio Wi-Fi',rssi:-42,enc:1},{ssid:'Visitor',rssi:-65,enc:0}]);
  if(path==='/api/wifi/status'){
    if(!wifiReady)return json({step:'idle'});
    if(Date.now()<wifiReady)return json({step:'checking'});
    if(Date.now()<wifiReady+15000)return json({step:'connected',ip:data.ip});
    wifiReady=0;
    return json({step:'idle'});
  }
  if(path==='/api/wifi/connect'&&req.method==='POST'){
    req.resume(); // No real credentials are needed or stored.
    wifiReady=Date.now()+1800;
    return ok();
  }
  if(path==='/api/put'||path==='/api/photo'){
    const edit=path==='/api/photo';
    let name=req.headers['x-name'];
    if(edit){
      try{name=decodeURIComponent(name)}catch{return send('text/plain','name',400)}
    }else{
      if(!name||!/^[-_0-9a-z]{1,28}\.bmp$/i.test(name))return send('text/plain','name',400);
      if(req.headers['x-create-only']!=='1'||names.includes(name))return send('text/plain','exists',409);
    }
    const chunks=[];let size=0;
    for await(const b of req){size+=b.length;if(size>385078)return send('text/plain','too large',413);chunks.push(b)}
    const bmp=Buffer.concat(chunks);
    if(bmp.length!==385078||bmp.readInt32LE(18)!==800||bmp.readInt32LE(22)!==480)return send('text/plain','bad BMP',400);
    if(edit){
      if(!names.includes(name))return send('text/plain','removed',404);
      if(req.headers['if-match']!==photoTag(photoSource(name)))return send('text/plain','changed',412);
    }else names.unshift(name);
    uploads.set(name,bmp);data.gver++;return ok();
  }
  if(path==='/api/del'){const i=names.indexOf(field('name'));if(i>=0){names.splice(i,1);data.gver++}if(data.fix===field('name'))data.fix='';uploads.delete(field('name'))}
  else if(path==='/api/fix')data.fix=field('name')==='0'?'':field('name');
  else if(path==='/api/cast') {data.mode=Number(field('mode')==='frame');data.mode?queue(field('next')?next():data.fix||next()):queue('',+data.seq[0])}
  else if(path==='/api/page')queue(field('img')||'',+field('n')-1);
  else if(path==='/api/imgevery'){data.ieve=Number(field('sec'));seen=Date.now()}
  else if(path==='/api/pages'){data.turn=Number(field('turn'));data.seq=field('seq');data.pm=Number(field('mask'))}
  else if(path==='/api/turn')data.turn=Number(field('sec'));
  else if(path==='/api/city')data.city=field('name');
  else if(path==='/api/cd'){data.pay=Number(field('pay'));data.cdd=field('date');data.cdn=field('name')}
  else if(path==='/api/market')data.live=field('live')==='1';
  else if(path==='/api/led'){if(field('color'))data.led=field('color');else data.bright=Number(field('bright'))}
  else if(path==='/api/refresh')queue('',data.page);
  else if(!['/api/log/clear','/api/quote/clear'].includes(path))return send('text/plain','unknown endpoint',404);
  ok();
});
server.listen(18753,'127.0.0.1',()=>console.log('Local simulation '+base+' — Ctrl+C to stop.'));
