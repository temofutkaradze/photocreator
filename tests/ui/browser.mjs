// Interface checks in Chromium (the engine inside WebView2), with the same security headers as the app.
// The native host is replaced by this small server. Run: node tests/ui/browser.mjs
// Optional private fixture paths: STUDIO_PHOTO, STUDIO_MASK, STUDIO_META.
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import assert from 'node:assert/strict';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright';
import { checkMultiCircle, mockEngine } from './multicircle-checks.mjs';
const root=path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))));
const output=path.join(root,'.test-output');await fs.mkdir(output,{recursive:true});
const docs=path.join(root,'ui'),fixtures=path.join(root,'tests/ui/fixtures');
const started=performance.now();
const types={'.html':'text/html','.js':'text/javascript','.css':'text/css','.png':'image/png','.json':'application/json'};
const server=http.createServer(async(req,res)=>{
  try{const pathname=decodeURIComponent(new URL(req.url,'http://localhost').pathname);
    let file=path.resolve(docs,'.'+(pathname==='/'?'/index.html':pathname));
    if(!file.startsWith(docs+path.sep)){res.writeHead(403).end();return;}
    if(pathname==='/js/legacy-render.js')file=path.join(fixtures,'legacy-render.js');
    if(file.endsWith('.html'))res.setHeader('Content-Security-Policy',"default-src 'self'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; object-src 'none'");
    res.setHeader('Content-Type',types[path.extname(file)]||'application/octet-stream');res.end(await fs.readFile(file));
  }catch{res.writeHead(404).end();}
});
await new Promise(r=>server.listen(0,'127.0.0.1',r));
let browser;const report={checks:[],errors:[],externalRequests:[],downloads:[]};
const check=(name)=>{report.checks.push(name);console.log('PASS '+name);};
try{
  browser=await chromium.launch({headless:true,args:['--renderer-process-limit=1','--disable-gpu']});
  const page=await browser.newPage({viewport:{width:1280,height:950}});page.setDefaultTimeout(20000);
  const base=process.env.STUDIO_BASE_URL||`http://127.0.0.1:${server.address().port}/`;
  page.on('pageerror',e=>report.errors.push(e.message));page.on('request',r=>{const url=new URL(r.url()),localBlob=url.protocol==='blob:'&&url.origin===new URL(base).origin;if(!r.url().startsWith(base)&&!localBlob)report.externalRequests.push(r.url());});
  await page.goto(base);await page.waitForFunction(()=>document.getElementById('background-tag').value);
  await page.evaluate(async()=>{window.testState=(await import(document.querySelector('script[type=module]').src)).state;});
  assert.equal(await page.locator('#pop-toggle').isChecked(),false);assert.equal(await page.locator('#smart-toggle').isChecked(),false);check('Both effects default OFF');
  for(const viewport of [{width:1280,height:950},{width:1366,height:768},{width:1024,height:600}]){
    await page.setViewportSize(viewport);
    await page.evaluate(()=>scrollTo(0,0));
    const before=await page.locator('#poster').boundingBox(),toolbar=await page.locator('#modes').boundingBox();
    assert.ok(toolbar.y+toolbar.height<=before.y);
    const availableWidth=await page.locator('.workspace').evaluate(el=>el.clientWidth);
    assert.ok(before.width>=Math.min(520,availableWidth)-1,'Preview must use the previous width-based size, even on short screens');
    assert.ok(Math.abs(before.width/before.height-.8)<.002);
    await page.locator('.inspector').evaluate(el=>el.scrollTop=el.scrollHeight);
    const after=await page.locator('#poster').boundingBox();assert.deepEqual(after,before);
    const scrolling=await page.evaluate(()=>({panel:document.querySelector('.inspector').scrollTop,page:scrollY,overflow:document.documentElement.scrollWidth>innerWidth}));
    assert.ok(scrolling.panel>0);assert.equal(scrolling.page,0);assert.equal(scrolling.overflow,false);
    const panelScroll=scrolling.panel;
    await page.locator('.workspace').evaluate(el=>el.scrollTop=el.scrollHeight);
    assert.equal(await page.locator('.workspace').evaluate(el=>el.scrollTop),0,'Left workspace must not be an internal scrolling panel');
    await page.evaluate(()=>scrollTo(0,400));assert.ok(await page.evaluate(()=>scrollY>0),'Left content uses document scrolling');
    assert.equal(await page.locator('.inspector').evaluate(el=>el.scrollTop),panelScroll);
    await page.evaluate(()=>scrollTo(0,0));
    await page.locator('.inspector').evaluate(el=>el.scrollTop=0);
  }
  check('Large 4:5 preview uses normal document scrolling; only the right inspector scrolls internally');
  await page.setViewportSize({width:1280,height:950});
  await page.locator('#background-file').setInputFiles(path.join(fixtures,'orientation-6.jpg'));
  await page.waitForFunction(()=>document.querySelector('#background-info').textContent.includes('40 × 80'));
  const orientation=await page.evaluate(async()=>{const s=(await import(document.querySelector('script[type=module]').src)).state.background.source,c=document.createElement('canvas');c.width=40;c.height=80;const g=c.getContext('2d');g.drawImage(s.bitmap,0,0);return {top:[...g.getImageData(20,10,1,1).data],bottom:[...g.getImageData(20,70,1,1).data]};});
  assert.ok(orientation.top[0]>200&&orientation.bottom[2]>200);check('EXIF orientation normalizes dimensions and original RGB correctly');
  const fixture=await page.evaluate(async()=>{
    const c=document.createElement('canvas');c.width=120;c.height=150;const g=c.getContext('2d');g.fillStyle='#14678d';g.fillRect(0,0,120,150);g.fillStyle='#fa5d31';g.fillRect(52,5,40,140);return c.toDataURL().split(',')[1];
  });
  const photo={name:'fixture.png',mimeType:'image/png',buffer:Buffer.from(fixture,'base64')};
  await page.locator('#background-file').setInputFiles(photo);await page.waitForFunction(()=>!document.querySelector('#export').disabled);
  await page.locator('#circle-file').setInputFiles(photo);await page.waitForFunction(()=>!document.querySelector('#remove-circle').disabled);
  check('Original uploads and normal circle editing');
  for(const mode of ['layout','circle','background']){
    const button=page.locator(`[data-mode="${mode}"]`);await button.focus();await page.keyboard.press('Enter');
    assert.equal(await button.getAttribute('aria-pressed'),'true');assert.ok(await button.evaluate(el=>el.classList.contains('selected')));
    await page.locator('#zoom').evaluate(el=>{el.value=2;el.dispatchEvent(new Event('input',{bubbles:true}));});
    const old=await page.evaluate(async()=>{const{state}=await import(document.querySelector('script[type=module]').src);return {layout:{...state.layout},circle:{...state.circle.focal},background:{...state.background.focal}};});
    const r=await page.locator('#poster').boundingBox();await page.mouse.move(r.x+r.width/2,r.y+r.height/2);await page.mouse.down();await page.mouse.move(r.x+r.width/2+15,r.y+r.height/2+15,{steps:3});await page.mouse.up();
    const current=await page.evaluate(async()=>{const{state}=await import(document.querySelector('script[type=module]').src);return {layout:{...state.layout},circle:{...state.circle.focal},background:{...state.background.focal}};});
    assert.notDeepEqual(current[mode],old[mode]);
  }
  await page.click('#reset-layout');check('All three relocated modes retain keyboard activation, highlight, zoom and drag');
  // Synthetic masks test compositor invariants, not segmentation accuracy.
  const pixelChecks=await page.evaluate(async()=>{
    const {state}=await import(document.querySelector('script[type=module]').src),{Mask}=await import('./js/masks.js'),{Renderer}=await import('./js/render.js');
    const r=new Renderer(),c=document.createElement('canvas'),g=c.getContext('2d');
    const mask=new Mask(120,150);for(let y=0;y<150;y++)for(let x=52;x<92;x++)mask.data[y*120+x]=1;
    state.background.mask=mask;state.circle.mask=new Mask(120,150,mask.data.slice());state.layout.x=50;state.layout.y=30;
    const render=()=>{r.render(c,state);return g.getImageData(0,0,1080,1350).data;};
    state.pop=false;state.smart=false;const normal=render();
    state.smart=true;const smart=render();state.pop=true;const both=render();state.smart=false;const pop=render();
    let outside=0,smartChanges=0,popChanges=0,bothChanges=0;
    for(let y=0;y<1350;y++)for(let x=0;x<1080;x++){
      const i=(y*1080+x)*4;
      const diff=(a,b)=>a[i]!==b[i]||a[i+1]!==b[i+1]||a[i+2]!==b[i+2];
      if(diff(normal,smart)){smartChanges++;if(Math.hypot(x+.5-540,y+.5-405)>225)outside++;}
      if(diff(normal,pop))popChanges++;if(diff(normal,both))bothChanges++;
    }
    // Fully opaque foreground restores precisely the original background raster.
    state.circle.source=null;const background=render();let playerErrors=0;
    for(let y=200;y<500;y++)for(let x=490;x<650;x++){const i=(y*1080+x)*4;for(let k=0;k<3;k++)if(smart[i+k]!==background[i+k])playerErrors++;}
    r.dispose();return{outside,smartChanges,popChanges,bothChanges,playerErrors};
  });
  assert.equal(pixelChecks.outside,0);assert.equal(pixelChecks.playerErrors,0);assert.ok(pixelChecks.smartChanges>0&&pixelChecks.popChanges>0&&pixelChecks.bothChanges>0);report.pixelChecks=pixelChecks;check('Independent effects, combined layering, zero changes outside circle, exact opaque player RGB');
  // Restore via the real input handler.
  await page.locator('#circle-file').setInputFiles(photo);await page.waitForFunction(()=>!document.querySelector('#remove-circle').disabled);
  async function download(name){const begin=performance.now(),promise=page.waitForEvent('download',{timeout:30000});await page.click('#export');const d=await promise;await d.saveAs(path.join(output,name));const bytes=await fs.readFile(path.join(output,name));report.downloads.push({name,...(name.endsWith('.png')?{width:bytes.readUInt32BE(16),height:bytes.readUInt32BE(20)}:{}),bytes:bytes.length,downloadMs:Math.round(performance.now()-begin)});return bytes;}
  let bytes=await download('poster-1080.png');assert.equal(bytes.readUInt32BE(16),1080);assert.equal(bytes.readUInt32BE(20),1350);check('Actual browser full-poster PNG download 1080 × 1350');
  await page.selectOption('#export-size','2');bytes=await download('poster-2160.png');assert.equal(bytes.readUInt32BE(16),2160);assert.equal(bytes.readUInt32BE(20),2700);check('Actual browser full-poster PNG download 2160 × 2700');await page.selectOption('#export-size','1');
  await page.selectOption('#export-type','image/jpeg');bytes=await download('poster-1080.jpg');assert.equal(bytes.readUInt16BE(0),0xffd8);await page.selectOption('#export-type','image/png');check('Separate high-quality JPEG export');
  await page.click('[data-edit="background"]');await page.click('[data-tool="erase"]');const rect=await page.locator('#mask-editor canvas').boundingBox();await page.mouse.move(rect.x+rect.width*.55,rect.y+rect.height*.5);await page.mouse.down();await page.mouse.move(rect.x+rect.width*.6,rect.y+rect.height*.55,{steps:5});await page.mouse.up();await page.click('[data-undo]');await page.click('#close-editor');check('Manual correction and Undo via actual UI');
  const rejection=await page.evaluate(async()=>{
    const{state}=await import(document.querySelector('script[type=module]').src),{validateMetadata}=await import('./js/masks.js');try{validateMetadata({version:1},state.background.source,120,150);return false;}catch{return true;}
  });assert.equal(rejection,true);check('Invalid imported metadata rejected');
  // Delay one real decode: a later selection must win even if the first finishes last.
  await page.evaluate(()=>{const original=createImageBitmap.bind(window);let first=true;window.createImageBitmap=async(...args)=>{if(first){first=false;await new Promise(r=>window.releaseDecode=r);}return original(...args);};window.restoreDecode=()=>window.createImageBitmap=original;});
  await page.locator('#background-file').setInputFiles({...photo,name:'old.png'});
  await page.waitForFunction(()=>!!window.releaseDecode);
  await page.locator('#background-file').setInputFiles({...photo,name:'new.png'});
  await page.waitForFunction(()=>window.testState.background.source.file.name==='new.png');
  await page.evaluate(()=>{window.releaseDecode();window.restoreDecode();});
  await page.waitForTimeout(100);
  assert.equal(await page.evaluate(async()=>(await import(document.querySelector('script[type=module]').src)).state.background.source.file.name),'new.png');check('Stale photo decode cannot replace the latest upload');
  // Deterministic stand-in for the native engine: protocol only, not model quality.
  await mockEngine(page,400);
  await page.click('#process-background');await page.waitForFunction(()=>!document.querySelector('#cancel').hidden);await page.click('#cancel');
  await page.waitForTimeout(500);assert.equal(await page.evaluate(()=>window.testState.background.mask),null);check('Cancellation stops a pending run and preserves current state');
  await page.click('#process-background');await page.waitForFunction(()=>!document.querySelector('#cancel').hidden);
  await page.locator('#background-file').setInputFiles({...photo,name:'replacement.png'});
  await page.waitForFunction(()=>window.testState.background.source.file.name==='replacement.png');
  await page.waitForTimeout(500);assert.equal(await page.evaluate(()=>window.testState.background.mask),null);check('Replacing a photo invalidates pending segmentation');
  await page.click('#process-background');await page.waitForFunction(()=>!!window.testState.background.mask);
  assert.equal(await page.evaluate(()=>{const m=window.testState.background.mask;return m.data.every(v=>v===1)&&m.width===120&&m.height===150;}),true);check('Native result becomes the editable mask at the right size');
  await page.unroute('**/api/segment*');
  await mockEngine(page,450);
  await page.route('**/api/progress*',async route=>{await new Promise(r=>setTimeout(r,400));await route.fulfill({contentType:'application/json',body:'{"stage":"compute","percent":-1}'}).catch(()=>{});});
  await page.click('#process-background');await page.waitForFunction(()=>document.querySelector('#status').textContent.includes('mask ready'));
  await page.waitForTimeout(900);assert.match(await page.locator('#status').textContent(),/mask ready/);check('A late progress answer cannot overwrite the finished status');
  await page.unroute('**/api/segment*');await page.unroute('**/api/progress*');
  await checkMultiCircle(page,photo,check);
  for(const width of [390,820]){await page.setViewportSize({width,height:844});assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));const toolbar=await page.locator('#modes').boundingBox(),photo=await page.locator('#poster').boundingBox();assert.ok(toolbar.y+toolbar.height<=photo.y);await page.evaluate(()=>scrollTo(0,500));assert.ok(await page.evaluate(()=>scrollY>0));await page.evaluate(()=>scrollTo(0,0));}
  await page.setViewportSize({width:390,height:844});await page.screenshot({path:path.join(output,'mobile-editor.png'),fullPage:true});check('Mobile and tablet use normal page scrolling with toolbar above the image');
  await page.setViewportSize({width:1280,height:950});
  assert.deepEqual(report.errors,[]);assert.deepEqual(report.externalRequests,[]);check('No browser errors or third-party requests during manual/import editing');
}finally{
  await browser?.close();server.close();report.elapsedMs=Math.round(performance.now()-started);await fs.writeFile(path.join(output,'browser-report.json'),JSON.stringify(report,null,2));
}
