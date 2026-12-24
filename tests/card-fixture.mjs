// 浏览器预览和交互测试共用。所有文件内容都留在内存中。
export const memory={
  heap:327680,free:155172,heapMin:74000,heapMax:114688,
  psram:8388608,psFree:5242880,psMin:3954560,psMax:4194304,
  flash:16777216,flashHz:80000000,appSize:1820832,appCap:14680064
};

export function mockCard(){
  let version=1;
  const entries=new Map();
  const child=(base,n)=>(base==='/'?'':base)+'/'+n;
  const parent=p=>p.slice(0,p.lastIndexOf('/'))||'/';
  const put=(p,data,lock)=>entries.set(p,{dir:data==null,data,lock});
  for(const p of ['/','/img','/fonts','/quotes','/alm'])put(p,null,'system');
  put('/文档');
  put('/config.json','{}','private');
  put('/.epd-upload-123abc.part','unfinished','partial');
  put('/boot.log','System ready\n','system');
  put('/使用说明.txt','这是模拟器中的示例文档。');
  put('/fonts/ui.ttc',Buffer.alloc(1024),'system');
  put('/文档/示例文件夹');
  for(let i=1;i<=27;i++)put('/文档/笔记 '+i+'.txt','Note #'+i);
  const fail=(status,msg)=>new Response(msg,{status});
  return async req=>{
    const {pathname,searchParams:q}=new URL(req.url);
    const stamp=String(version);
    if(pathname==='/api/files'){
      const path=q.get('path'),start=Number(q.get('start')),filter=(q.get('q')||'').toLowerCase();
      if(!entries.get(path)?.dir)return fail(404,'找不到目录');
      const items=[];
      for(const [p,it] of entries){
        const n=p.slice(p.lastIndexOf('/')+1);
        if(p!=='/'&&parent(p)===path&&n.toLowerCase().includes(filter))
          items.push({n,dir:it.dir,s:it.dir?0:Buffer.byteLength(it.data),lock:it.lock});
      }
      return Response.json({path,stamp,n:items.length,limit:24,items:items.slice(start,start+24)});
    }
    if(req.headers.get('X-SD-Revision')!==stamp)return fail(412,'目录已变化，请刷新后重试');
    const form=new URLSearchParams(pathname.endsWith('/change')?await req.text():'');
    const op=form.get('op')||pathname.split('/').pop();
    const path=op==='upload'?decodeURIComponent(req.headers.get('X-Path')):q.get('path')||form.get('path');
    const item=entries.get(path);
    if(op!=='upload'&&!item)return fail(404,'文件或目录已不存在');
    if(item?.lock==='private'||(item?.lock==='partial'?op!=='delete':item?.lock&&!['mkdir','download'].includes(op)))return fail(403,'系统文件受保护');
    if(op==='download')return new Response(item.data, {headers:{'Content-Type':'application/octet-stream'}});
    if(op==='delete'){
      if([...entries.keys()].some(p=>p.startsWith(path+'/')))return fail(423,'只能删除空文件夹');
      entries.delete(path);
    }else{
      const dest=op==='upload'?path:child(op==='mkdir'?path:parent(path),form.get('name'));
      if([...entries.keys()].some(p=>p.toLowerCase()===dest.toLowerCase()))return fail(409,'已存在同名文件或目录');
      if(!entries.get(parent(dest))?.dir)return fail(404,'找不到目录');
      if(op==='upload')put(path,Buffer.from(await req.arrayBuffer()));
      else if(op==='mkdir')put(dest);
      else if(op==='rename'){
        for(const [p,it] of [...entries])if(p===path||p.startsWith(path+'/')){
          entries.delete(p);entries.set(dest+p.slice(path.length),it);
        }
      }else return fail(400,'操作无效');
    }
    return Response.json({stamp:String(++version)});
  };
}
