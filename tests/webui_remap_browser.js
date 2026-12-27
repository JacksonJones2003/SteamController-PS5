/* Playwright CLI function, no product dependency. Requires webui_preview.py.
   Run: playwright-cli run-code --filename tests/webui_remap_browser.js
   The only API here is a loopback RAM fixture; this is not PS5 runtime proof. */
async (page) => {
  page = await page.context().newPage(); // Fresh document; never discard a user's open page.
  const passed = [];
  const check = (ok, name) => { if (!ok) throw new Error(name); passed.push(name); };
  const waitForFunction=page.waitForFunction.bind(page);
  page.waitForFunction=async(...args)=>{try{return await waitForFunction(...args)}catch(error){throw new Error(error.message+"; last check: "+passed.at(-1)+"; predicate: "+args[0])}};
  const value = k => page.evaluate(k => cur[k], k);
  const source = k => page.locator(`#steamStage svg:not([hidden]) .ctl[data-k="${k}"]`);
  const view = (name, v) => page.locator(`.viewswitch[data-controller="${name}"] button[data-view="${v}"]`).click();
  const selected = async k => (await page.locator(`#dualStage .destination[data-out="${k}"].assigned`).count()) > 0;
  const open = async k => { await source(k).click(); await page.locator('#sheet.show').waitFor(); };
  const picker = k => page.locator('#pick .g-' + k);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.addInitScript(()=>{window.originalConfirm=window.confirm});
  await page.setViewportSize({width:1440, height:1050});
  await page.goto('http://127.0.0.1:8765/#remap/profile=default/buttons');
  await page.waitForFunction(() => saved !== '' && profiles.length === 2);
  const base = await page.evaluate(() => 'name=Default\n' + Object.entries(DEFAULTS).map(([k,v])=>k+'='+v).join('\n') + '\nSHIFT=L4\nDEADZONE=9\n' + BITS.map(k=>['long','double','shift'].map(a=>k+'.'+a+'=NONE\n').join('')+k+'.turbo=0\n'+k+'.toggle=0\n').join('')+'LT.full=NONE\nRT.full=NONE\n');
  await page.request.post('http://127.0.0.1:8765/api/profile?id=default', {headers:{Authorization:'Bearer preview-only'},data:base});
  await page.reload();await page.waitForFunction(() => saved !== '' && cur.A === 'CROSS');
  // Portal regression matrix. Each context uses the loopback RAM fixture.
  {
    const browser=page.context().browser(),root='http://127.0.0.1:8765/';
    const consoleTab=await browser.newContext({viewport:{width:1280,height:720},reducedMotion:'reduce'});
    const tv=await consoleTab.newPage();
    tv.on('pageerror',error=>errors.push(error.message));
    let unavailable=503,paused=false;
    await tv.route('**/api/profile?id=default',r=>unavailable?r.fulfill({status:unavailable,body:'offline'}):r.continue());
    await tv.route('**/api/status',r=>r.fulfill({json:{connected:1,battery:98,paused:+paused,active:'default',
      title:'PPSA00001',active_name:'Default',override:'default'}}));
    await tv.goto(root+'#remap/profile=default/buttons');
    await tv.locator('#loadError').waitFor();
    check(await tv.evaluate(()=>{
      openSheet('A');
      return !sheetKey&&$('#steamStage').closest('[inert]')&&$('#n_DEADZONE').closest('[inert]')!==null&&
        !$('#retryLoad').closest('[inert]')&&!$('#prof').closest('[inert]');
    }),'unloaded profile blocks both diagrams and settings while keeping recovery available');
    check(await tv.locator('#profileRecovery').isHidden(),'transport failure offers retry without resetting Default');
    unavailable=404;
    await tv.evaluate(()=>load('default',true));
    check(await tv.evaluate(()=>!$('#profileRecovery').hidden&&$('#recoverDefault').textContent==='Create Default'&&
      !/backup/i.test($('#profileRecovery').textContent)),'missing Default offers creation without suggesting a backup');
    let creates=0;
    await tv.route('**/api/recover-default',async route=>{
      creates++;
      check(route.request().headers()['x-profile-revision']==='new','creation requires a missing file');
      if(creates===1)return route.fulfill({status:409,body:'Default changed. Retry loading.'});
      unavailable=false;
      await route.fulfill({status:200,body:'Default created'});
    });
    await tv.evaluate(async()=>{window.confirm=()=>false;await $('#recoverDefault').onclick()});
    check(!creates,'canceling creation makes no request');
    await tv.evaluate(async()=>{window.confirm=()=>true;await $('#recoverDefault').onclick()});
    check(creates===1&&await tv.evaluate(()=>!$('#loadError').hidden&&!$('#recoverDefault').disabled),
      'concurrent creation leaves Retry loading available');
    await tv.locator('#recoverDefault').click();
    await tv.waitForFunction(()=>saved!==''&&$('#nowBadge').textContent.includes('Locked'));
    check(await tv.evaluate(()=>!$('#steamStage').closest('[inert]')&&!$('#nowSub').textContent.includes('automatically')),
      'successful first load unlocks editing and manual mode does not promise automatic switching');
    check(creates===2&&await tv.evaluate(()=>$('#profileRecovery').hidden&&$('#toast').textContent==='Default created'),
      'creation reads Default back and unlocks the editor');
    await tv.unroute('**/api/recover-default');
    check(await tv.evaluate(()=>{
      const previous={...cur};
      const change=(key,value)=>{
        const n=$('#n_'+key);n.value=value;n.oninput();
        const observer=new MutationObserver(()=>{});
        observer.observe($('#save'),{childList:true});
        n.onchange();
        const quiet=!observer.takeRecords().length;observer.disconnect();
        return [cur[key],n.value,quiet].join('/');
      };
      const ok=change('LONG_MS','427')==='450/450/true'&&change('GYRO_STEADINESS','1.25')==='13/1.3/true'&&
        change('GYRO_STEADINESS','')==='13/1.3/true'&&change('LONG_MS','2100')==='2000/2000/true';
      cur=previous;render();return ok;
    }),'number blur preserves the Save target after rounding, scaling and clearing, and clamps out-of-range values');
    const visibleSection=(t,id)=>t.evaluate(id=>{
      const top=document.querySelector('#sec-'+id).getBoundingClientRect().top;
      return top>=document.querySelector('#tab-'+tab+' nav.sub').getBoundingClientRect().bottom-2&&top<innerHeight-24;
    },id);
    for(const id of ['gyro','timing','sticks']){
      await tv.locator('#tab-remap nav.sub button[data-sec="'+id+'"]').click();
      check(await visibleSection(tv,id),'Remap scrolls to content for '+id);
    }
    await tv.locator('#tabbtn-help').click();
    for(const id of ['log','ingame','diagnostics']){
      await tv.locator('#tab-help nav.sub button[data-sec="'+id+'"]').press('Enter');
      check(await visibleSection(tv,id),'Settings scrolls to content for '+id);
    }
    await tv.locator('#tabbtn-remap').click();
    await tv.waitForTimeout(450);
    for(const selector of ['.seg[data-k=LPAD]','.seg[data-g=GYRO_AXIS]','.seg[data-g=RSTICK]','#tfxPre']){
      const option=tv.locator(selector+' button[aria-pressed=false]').first();
      await option.press('Enter');
      check(await tv.evaluate(sel=>document.activeElement.matches(sel+' button[aria-pressed=true]'),selector),
        'keyboard selection retains focus in '+selector);
    }
    await tv.locator('#revert').click();
    paused=true;await tv.waitForFunction(()=>$('#conn').textContent.includes('Paused'));
    for(const width of [981,1024,1152]){
      await tv.setViewportSize({width,height:720});
      check(await tv.evaluate(()=>document.documentElement.scrollWidth<=innerWidth&&
        $('.pill').getBoundingClientRect().right<=innerWidth),'paused status fits width '+width);
    }
    // Keep only request deadlines short. The fake server never retries a write.
    await tv.evaluate(()=>{
      const timer=window.setTimeout,original=window.fetch;
      window.setTimeout=(fn,ms,...args)=>timer(fn,ms===8000?180:ms,...args);
      window.baseFetch=original;window.hold='list';window.writes=0;window.toggles=0;window.reads=0;
      const stall=signal=>new Promise((resolve,reject)=>signal?.addEventListener('abort',
        ()=>reject(new DOMException('timeout','AbortError')),{once:true}));
      window.fetch=async(path,opt={})=>{
        if(path.startsWith('/api/profiles?')&&window.hold==='list')return stall(opt.signal);
        if(path.startsWith('/api/profile?')&&opt.method==='POST'){
          window.writes++;
          const response=await original(path,opt);
          return {ok:true,text:()=>stall(opt.signal)};
        }
        if(path.startsWith('/api/phone')){
          if(opt.method==='POST'){window.toggles++;return stall(opt.signal)}
          window.reads++;return Response.json({enabled:false,paired:false,url:'',code:'',code_ms:0,code_id:3});
        }
        return original(path,opt);
      };
      refreshList();
    });
    await tv.waitForFunction(()=>!$('#listError').hidden,null,{timeout:2500});
    await tv.evaluate(()=>{window.hold='';return refreshList()});
    check(await tv.evaluate(()=>$('#listError').hidden&&!!saved),'list timeout releases the editor and permits retry');
    await tv.evaluate(()=>{cur.DEADZONE='28';render();saveCurrent()});
    await tv.waitForFunction(()=>!saving,null,{timeout:3500});
    check(await tv.evaluate(()=>window.writes===1&&!isDirty()&&cur.DEADZONE==='28'&&!$('#save').disabled),
      'lost POST response confirmed by readback, no repeated write');
    await tv.evaluate(()=>{
      const original=window.fetch;
      window.fetch=async(path,opt={})=>{
        if(path.startsWith('/api/profile?')&&opt.method==='POST'){
          window.writes++;throw new DOMException('timeout','AbortError');
        }
        return original(path,opt);
      };
      cur.DEADZONE='27';render();return saveCurrent();
    });
    await tv.locator('#checkSave').click();
    await tv.waitForFunction(()=>!saving);
    check(await tv.evaluate(()=>window.writes===2&&isDirty()&&cur.DEADZONE==='27'&&
      !$('#revert').disabled&&!$('#save').disabled),'unknown write keeps mismatched draft and permits read-only retry');
    await tv.locator('#phoneOpen').click();
    await tv.waitForFunction(()=>window.reads===1);
    await tv.locator('#phoneStart').click();
    await tv.waitForFunction(()=>window.reads>=2&&!$('#phoneStart').disabled,null,{timeout:2500});
    check(await tv.evaluate(()=>window.toggles===1&&$('#phoneState').hidden),
      'phone setup timeout releases controls and refreshes without retrying POST');
    await tv.locator('#phoneDialog form button').click();
    // Timeout after the write committed, then lose the first verification GET.
    await tv.evaluate(async()=>{
      window.fetch=window.baseFetch;
      await load('default',true,false);
      window.fetch=async(path,opt={})=>{
        if(!path.startsWith('/api/profile?'))return baseFetch(path,opt);
        if(opt.method==='POST'){await (await baseFetch(path,opt)).text();throw new DOMException('timeout','AbortError')}
        throw new DOMException('timeout','AbortError')
      };
      setSl('DEADZONE',24);await saveCurrent();setSl('DEADZONE',27);
      window.fetch=baseFetch;await saveCurrent(undefined,true);
    });
    check(await tv.evaluate(()=>cur.DEADZONE==='27'&&parse(saved).DEADZONE==='24'&&isDirty()&&
      !saveUnconfirmed&&$('#conflict').hidden&&$('#checkSave').hidden),'check confirms only submitted values and preserves newer edits');
    check(await tv.evaluate(()=>saveCurrent()),'next save uses the confirmed revision');
    for(const action of ['primary','guard','rename'])check(await tv.evaluate(async action=>{
      let posts=0,lose=true;
      window.fetch=async(path,opt={})=>{
        if(!path.startsWith('/api/profile?'))return baseFetch(path,opt);
        if(opt.method==='POST')posts++;
        const r=await baseFetch(path,opt);
        if(lose)throw new DOMException('timeout','AbortError');
        return r;
      };
      setSl('DEADZONE',24);await saveCurrent();lose=false;
      setSl('DEADZONE',27);
      let stayed=true;
      if(action==='guard'){
        const leaving=canLeaveProfile();$('#guardSave').click();stayed=!await leaving;
      }else if(action==='rename'){
        const oldPrompt=window.prompt;
        window.prompt=()=>{stayed=!saveUnconfirmed&&parse(saved).DEADZONE==='24';return null};
        await $('#rename').onclick();window.prompt=oldPrompt;
      }else await $('#save').onclick();
      window.fetch=baseFetch;
      return stayed&&posts===1&&cur.DEADZONE==='27'&&parse(saved).DEADZONE==='24'&&isDirty()&&
        !saveUnconfirmed&&$('#conflict').hidden&&await saveCurrent();
    },action),action+' checks the pending write before it can submit newer edits');
    check(await tv.evaluate(async()=>{
      window.fetch=async(path,opt={})=>{
        const res=await baseFetch(path,opt);
        if(opt.method==='POST'){await res.text();throw new DOMException('timeout','AbortError')}
        return res;
      };
      cur=mergeImportedProfile(cur,{DEADZONE:'99',LONG_MS:'00170'});render();
      const ok=await saveCurrent();window.fetch=baseFetch;
      return ok&&cur.DEADZONE==='40'&&cur.LONG_MS==='170'&&!isDirty()&&$('#conflict').hidden;
    }),'lost reply compares canonical imported numbers without rounding valid timing');
    check(await tv.evaluate(()=>{
      const previous=status;status={active:'default',active_name:'Default',override:'PPSA00001'};renderNow();
      const text=$('#nowBadge').textContent;status=previous;renderNow();
      return text.includes('Default')&&text.includes('Browser fixture')&&!text.includes('Locked: Default');
    }),'unreadable locked profile distinguishes the requested profile and the fallback');
    check(await tv.evaluate(async()=>{
      const names=['lateCopy','Late copy'];let writes=0;
      window.confirm=()=>true;window.prompt=()=>names.shift();
      window.fetch=async(path,opt={})=>{
        const res=await baseFetch(path,opt);
        if(opt.method==='POST'){writes++;await res.text();throw new DOMException('timeout','AbortError')}
        return res;
      };
      await $('#dup').onclick();
      const copied=editing==='lateCopy'&&cur.name==='Late copy';
      await $('#del').onclick();window.fetch=baseFetch;
      return copied&&editing==='default'&&!profiles.some(p=>p.id==='lateCopy')&&writes===2;
    }),'lost create and delete replies are reconciled without repeating either write');
    check(await tv.evaluate(async()=>{
      setSl('DEADZONE',18);
      window.fetch=(path,opt={})=>{
        if(path==='/api/recover-default')throw new DOMException('timeout','AbortError');
        return baseFetch(path,opt);
      };
      await $('#recoverDefault').onclick();window.fetch=baseFetch;
      const kept=cur.DEADZONE==='18'&&isDirty();
      await load('default',true,false);return kept;
    }),'unknown Default recovery outcome retains an existing draft');
    for(const global of [false,true]){
      check(await tv.evaluate(async global=>{
        let calls=0,aborted=false;
        window.fetch=(path,opt={})=>{
          if(path!=='/api/settings-tile')return baseFetch(path,opt);
          calls++;
          if(global&&calls===1)return Promise.resolve(new Response('fallback',{status:409}));
          opt.signal?.addEventListener('abort',()=>aborted=true);
          return new Promise(()=>{});
        };
        try{
          const button=$('#tileInstall');
          await Promise.race([button.onclick(),new Promise(resolve=>setTimeout(resolve,1000))]);
          return aborted&&!button.disabled&&calls===(global?2:1)&&$('#tileStatus').textContent.includes('Check PS5 Media');
        }finally{window.fetch=baseFetch}
      },global),'stalled tile request releases button without replay, global='+global);
    }
    await tv.evaluate(()=>{
      window.stalls=[];
      window.fetch=(path,opt={})=>{
        if(opt.method!=='POST')return baseFetch(path,opt);
        stalls.push([path,!!opt.signal]);
        return new Promise((resolve,reject)=>opt.signal?.addEventListener('abort',()=>reject(new DOMException('timeout','AbortError'))))
      };
      const names=['deadlineCopy','Copy'];window.prompt=()=>names.shift();
      $('#dup').click();$('#mode').value='PPSA00001';$('#mode').dispatchEvent(new Event('change'));
      $('#pauseBtn').click();
    });
    await tv.waitForFunction(()=>stalls.length===3);
    check(await tv.evaluate(()=>stalls.every(x=>x[1])),'pause, override and duplicate cover the response with a deadline');
    await tv.waitForFunction(()=>!modeBusy&&!pauseBusy&&!$('#pauseBtn').disabled&&$('#mode').value==='default',null,{timeout:3500});
    check(await tv.evaluate(()=>stalls.length===3&&!$('#mode').disabled),'timeout reconciles pause and override without replay');
    await consoleTab.close();
    await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:base});
  }
  // End portal regression matrix.
  // Separate browser origins mirror the console and phone. The C socket
  // fixture covers real admission; this fixture exercises both UIs and save.
  const phoneUrl='http://192.0.2.10:8765/',pin='53820741',bearer='a'.repeat(64);
  let enabled=false,paired=false,phoneWrites=0,codeId=0,expireOnSave=false;
  await page.route('**/api/phone*',async route=>{
    const req=route.request(),post=req.method()==='POST';
    if(post){enabled=new URL(req.url()).searchParams.get('on')==='1';paired=false;codeId++}
    await route.fulfill({json:{enabled,paired,url:enabled?phoneUrl:'',code:post&&enabled?pin:'',code_ms:enabled&&!paired?300000:0,code_id:codeId}});
  });
  await page.locator('#phoneOpen').click();
  await page.waitForFunction(()=>document.querySelector('#phoneNote').textContent==='Phone access is off.');
  check(!await page.locator('#phoneState').isVisible(),'opening phone popup does not enable LAN');
  await page.locator('#phoneStart').click();
  await page.waitForFunction(()=>document.querySelector('#phoneCode').textContent==='5382 0741');
  check(await page.locator('#phoneAddress').inputValue()===phoneUrl &&
    await page.locator('#phoneQr').evaluate(canvas=>canvas.width>25&&canvas.width===canvas.height),
    'console shows matching LAN address, offline QR canvas and pairing code');
  check(await page.evaluate(async()=>{
    const original=window.fetch,old=$('#phoneQr').toDataURL(),url='http://192.0.2.11:8765/';
    try{
      window.fetch=async()=>new Response(JSON.stringify({enabled:true,url,code:'12345678',code_ms:300000,code_id:27}));
      await changePhone(true);
      const updated=$('#phoneAddress').value===url&&$('#phoneQr').toDataURL()!==old;
      window.fetch=async()=>new Response('Check network',{status:503});
      await changePhone(true);
      return updated&&$('#phoneState').hidden&&!$('#phoneAddress').value&&!$('#phoneCode').textContent&&
        $('#phoneNote').textContent==='Check network';
    }finally{window.fetch=original}
  }),'New code redraws the QR for a new address and clears stale details on network failure');
  await page.evaluate(()=>changePhone(true));
  await page.evaluate(async()=>{
    const now=Date.now;
    try{Date.now=()=>now()+301000;await refreshPhone()}finally{Date.now=now}
  });
  check(await page.evaluate(()=>$('#phoneCodeRow').hidden&&!$('#phoneCode').textContent&&$('#phoneNote').textContent.includes('New code')),
    'expired pairing code cannot be revived by polling');
  await page.locator('#phoneStart').click();
  await page.waitForFunction(()=>!$('#phoneCodeRow').hidden);
  codeId++;
  await page.evaluate(()=>refreshPhone());
  check(await page.locator('#phoneCodeRow').isHidden(),'code replacement on another page invalidates the displayed code');
  await page.locator('#phoneStart').click();
  await page.waitForFunction(()=>!$('#phoneCodeRow').hidden);
  for(const width of [320,1440]){
    await page.setViewportSize({width,height:1050});
    const fits=await page.locator('#phoneAddress').evaluate(input=>{
      const style=getComputedStyle(input),ctx=document.createElement('canvas').getContext('2d');
      ctx.font=style.font;
      return ctx.measureText('http://192.168.255.254:65535/').width <=
        input.clientWidth-parseFloat(style.paddingLeft)-parseFloat(style.paddingRight);
    });
    check(fits,'long IPv4 address and port fit at '+width+' px');
  }
  await page.locator('#phoneDialog').screenshot({path:'output/playwright/phone-popup.png'});
  await page.locator('#phoneDialog form button').click();
  check(enabled,'closing setup popup keeps phone session active');
  const mobile=await page.context().browser().newContext({viewport:{width:390,height:844},isMobile:true,hasTouch:true});
  try {
    const phone=await mobile.newPage();
    phone.on('pageerror',error=>errors.push(error.message));
    await phone.route(phoneUrl+'**',async route=>{
      const req=route.request(),path=new URL(req.url()).pathname;
      if(path==='/api/phone/pair') {
        if(!enabled||req.postData()!==pin){
          await route.fulfill({status:401,body:'Code incorrect'});return;
        }
        paired=true;await route.fulfill({body:bearer});return;
      }
      if(expireOnSave&&path==='/api/profile'&&req.method()==='POST'){
        expireOnSave=false;paired=false;
      }
      if(path.startsWith('/api/')&&(!paired||!enabled||req.headers().authorization!==('Bearer '+bearer))){
        await route.fulfill({status:401,body:'Pair the phone on PS5'});return;
      }
      if(path==='/api/status'){
        await route.fulfill({json:{connected:1,title:'',title_name:'',active:'default',active_name:'Default'}});
        return;
      }
      if(path==='/api/profile'&&req.method()==='POST')phoneWrites++;
      const response=await route.fetch({url:req.url().replace(phoneUrl,'http://127.0.0.1:8765/')});
      await route.fulfill({response});
    });
    await phone.goto(phoneUrl);
    await phone.locator('#phonePair[open]').waitFor();
    check(!await phone.locator('#tabbtn-help').isVisible()&&!await phone.locator('#phoneOpen').isVisible(),'phone shows only profile editing');
    await phone.evaluate(()=>{
      const original=window.fetch,timer=window.setTimeout;
      window.setTimeout=(fn,ms,...args)=>timer(fn,ms===8000?200:ms,...args);
      window.attempts=0;
      window.fetch=(path,opt={})=>{
        if(path==='/api/phone/pair'&&++window.attempts===1)
          return new Promise((resolve,reject)=>opt.signal?.addEventListener('abort',()=>reject(new DOMException('timeout','AbortError'))));
        return original(path,opt);
      };
    });
    await phone.locator('#phonePin').fill('12345678');
    await phone.locator('#phonePairForm button').click();
    await phone.waitForFunction(()=>$('#phonePairNote').textContent.includes('timed out'),null,{timeout:2500});
    check(await phone.evaluate(()=>window.attempts===1&&!$('#phonePairForm button').disabled),'pair timeout allows manual retry without replay');
    await phone.locator('#phonePin').fill('12345678');
    await phone.locator('#phonePairForm button').click();
    await phone.getByText('Code incorrect',{exact:true}).waitFor();
    await phone.locator('#phonePin').fill('5382 0741');
    await phone.locator('#phonePairForm button').click();
    await phone.waitForFunction(()=>saved!==''&&cur.A==='CROSS');
    check(!await phone.locator('#phonePair').isVisible(),'valid pairing code unlocks the phone editor');
    await phone.waitForFunction(()=>$('#conn').textContent==='Controller connected');
    check(await phone.evaluate(()=>$('#gyroLive').textContent.includes('available on the console')),'phone omitting gyro never implies disconnect');
    check(await phone.evaluate(()=>$('#nowBadge').textContent.includes('Active profile')&&
      !$('#nowSub').textContent.includes('automatically')&&!$('#sec-buttons small').textContent.includes('Press a button')&&
      !$('#gyroMeter').getClientRects().length),
      'mobile profile label and touch instructions use only available data');
    await phone.emulateMedia({reducedMotion:'reduce'});
    await phone.evaluate(()=>scrollTo(0,2000));await phone.waitForTimeout(150);
    check(await phone.evaluate(()=>{
      const nav=$('nav.sub'),rect=nav.getBoundingClientRect();
      return [nav,$('header')].every(el=>getComputedStyle(el).backgroundColor===getComputedStyle(document.body).backgroundColor)&&
        rect.top>=$('header').getBoundingClientRect().bottom-1&&
        nav.contains(document.elementFromPoint(innerWidth/2,rect.top+rect.height/2));
    }),'mobile sticky navigation stays above content after connection wraps the header');
    await phone.locator('button[data-sec=gyro]').tap();
    check(await phone.evaluate(()=>{
      const top=$('#sec-gyro').getBoundingClientRect().top;
      return top>=$('nav.sub').getBoundingClientRect().bottom&&top<innerHeight-30;
    }),'touch navigation reaches the actual gyro section');
    await phone.reload();
    await phone.waitForFunction(()=>saved!==''&&$('#conn').textContent==='Controller connected');
    await phone.waitForTimeout(300);
    check(await phone.evaluate(()=>{
      const top=$('#sec-gyro').getBoundingClientRect().top;
      return top>=$('nav.sub').getBoundingClientRect().bottom&&top<innerHeight-30;
    }),'reloading a gyro link keeps the heading below the mobile header');
    await phone.setViewportSize({width:844,height:390});
    await phone.waitForTimeout(360);
    check(await phone.evaluate(()=>{
      const top=$('#sec-gyro').getBoundingClientRect().top;
      return location.hash.endsWith('/gyro')&&top>=$('nav.sub').getBoundingClientRect().bottom&&top<innerHeight-30;
    }),'rotation keeps Gyro visible without a reload');
    await phone.evaluate(()=>{goSec('buttons',true);goSec('gyro');saveScroll()});
    await phone.reload();
    await phone.waitForFunction(()=>saved!==''&&$('#conn').textContent==='Controller connected');
    check(await phone.evaluate(()=>{
      const top=$('#sec-gyro').getBoundingClientRect().top;
      return top>=$('nav.sub').getBoundingClientRect().bottom&&top<innerHeight-30;
    }),'rotation and reload restore the section instead of stale portrait pixels');
    await phone.evaluate(()=>{goSec('gyro',true);scrollTo(0,0)});
    await phone.waitForFunction(()=>location.hash.endsWith('/buttons'),null,{timeout:1900});
    check(await phone.evaluate(()=>$('#tab-remap nav.sub [aria-current=true]').dataset.sec==='buttons'),
      'early manual scroll reconciles hash and highlight without a second event');
    await phone.setViewportSize({width:390,height:844});
    await phone.waitForTimeout(300);
    check(await phone.evaluate(()=>scrollY===0&&$('#prof').getBoundingClientRect().top>=hh()),
      'rotating at page top keeps the profile selector visible');
    await phone.locator('button[data-sec=buttons]').tap();
    await phone.locator('#steamStage svg:not([hidden]) .ctl[data-k="A"]').tap();
    await phone.locator('#clear').tap();
    await phone.locator('#pick .g-CIRCLE').tap();
    await phone.locator('#done').tap();
    await phone.locator('#save').tap();
    await phone.waitForFunction(()=>!isDirty()&&cur.A==='CIRCLE');
    check(phoneWrites===1,'phone saves and reads back through the existing profile API with bearer');
    await phone.locator('#n_DEADZONE').fill('21');
    await phone.locator('#save').tap();
    await phone.waitForFunction(()=>!isDirty()&&parse(saved).DEADZONE==='21');
    check(phoneWrites===2,'first Save tap after numeric input sends exactly one POST and reads back the new value');
    // The session expires on the POST itself, before the next status poll.
    expireOnSave=true;
    await phone.locator('#n_DEADZONE').fill('24');await phone.locator('#save').tap();
    await phone.locator('#phonePair[open]').waitFor();
    await phone.locator('#phonePin').fill(pin);await phone.locator('#phonePairForm button').tap();
    await phone.waitForFunction(()=>!$('#phonePair').open&&!$('#phonePairForm button').disabled&&!saving);
    check(phoneWrites===2&&await phone.evaluate(()=>!pendingSave&&!saveUnconfirmed&&isDirty()&&
      cur.DEADZONE==='24'&&parse(saved).DEADZONE==='21'&&$('#save').textContent==='Save changes'&&
      $('#checkSave').hidden&&$('#pstate').textContent==='Unsaved changes'),
      'rejected save followed by pairing keeps the draft and offers an explicit write, never a misleading Check save');
    await phone.locator('#save').tap();
    await phone.waitForFunction(()=>!isDirty()&&parse(saved).DEADZONE==='24');
    check(phoneWrites===3,'only another explicit Save writes the previously rejected draft');
    await phone.locator('#n_DEADZONE').fill('9');
    await phone.locator('#n_DEADZONE').fill('99');
    await phone.locator('#save').tap();
    await phone.waitForFunction(()=>!isDirty()&&parse(saved).DEADZONE==='40');
    check(phoneWrites===4&&await phone.locator('#n_DEADZONE').inputValue()==='40',
      'first Save tap clamps an out-of-range phone value and sends exactly one write');
    paired=false;await phone.reload();
    await phone.locator('#phonePair[open]').waitFor();
    await phone.locator('#phonePin').fill(pin);await phone.locator('#phonePairForm button').tap();
    await phone.waitForFunction(()=>saved!==''&&profiles.length>0&&cur.A==='CIRCLE',null,{timeout:3500});
    check(await phone.evaluate(()=>$('#loadError').hidden&&$('#listError').hidden),'cold re-pair loads the profile and list');
    paired=false;await phone.locator('#phonePair[open]').waitFor();
    await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:'DEADZONE=12\n'});
    await phone.locator('#phonePin').fill(pin);await phone.locator('#phonePairForm button').tap();
    await phone.waitForFunction(()=>cur.DEADZONE==='12'&&!$('#phonePair').open,null,{timeout:3500});
    check(await phone.evaluate(()=>!isDirty()&&parse(saved).DEADZONE==='12'),'re-pair refreshes a clean editor and revision');
    check(await phone.evaluate(async()=>{
      const original=window.fetch;
      let release,held,first=true;
      const gate=new Promise(r=>release=r),ready=new Promise(r=>held=r);
      window.fetch=async(path,opt={})=>{
        const res=await original(path,opt);
        if(first&&path.startsWith('/api/profile?')&&opt.method!=='POST'){
          first=false;held();await gate;
        }
        return res;
      };
      setSl('DEADZONE',26);
      const pending=rejoinEditor();await ready;
      const ok=await saveCurrent();release();await pending;window.fetch=original;
      const retained=ok&&cur.DEADZONE==='26'&&parse(saved).DEADZONE==='26'&&!isDirty()&&$('#conflict').hidden;
      setSl('DEADZONE',12);return retained&&await saveCurrent();
    }),'stale rejoin cannot roll back a confirmed save or its revision');
    // Block the old confirmation after consuming its body. The next pairing
    // deliberately reuses the same fixture token to exercise session identity.
    await phone.evaluate(async()=>{
      const original=window.fetch,gate=new Promise(r=>window.releaseRead=r);
      let held;const ready=new Promise(r=>held=r);
      window.fetch=async(path,opt={})=>{
        const res=await original(path,opt);
        if(path.startsWith('/api/profile?')&&opt.method!=='POST'){
          window.fetch=original;
          const snapshot=new Response(await res.text(),{status:res.status,headers:res.headers});
          held();await gate;return snapshot;
        }
        return res;
      };
      setSl('DEADZONE',26);window.oldWrite=saveCurrent();await ready;
    });
    paired=false;await phone.locator('#phonePair[open]').waitFor();
    await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:'DEADZONE=15\n'});
    await phone.locator('#phonePin').fill(pin);await phone.locator('#phonePairForm button').tap();
    await phone.waitForFunction(()=>!$('#phonePair').open);
    await phone.evaluate(async()=>{window.releaseRead();await window.oldWrite});
    await phone.waitForFunction(()=>!$('#phonePairForm button').disabled&&!saving);
    check(await phone.evaluate(()=>isDirty()&&cur.DEADZONE==='26'&&!$('#conflict').hidden&&
      $('#toast').textContent!=='Saved and confirmed'),'re-pair during save rejects a stale confirmation and retains the draft');
    await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:'DEADZONE=12\n'});
    await phone.evaluate(async()=>{await load('default',true);cur.DEADZONE='26';render()});
    paired=false;await phone.locator('#phonePair[open]').waitFor();
    await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:'DEADZONE=15\n'});
    await phone.locator('#phonePin').fill(pin);await phone.locator('#phonePairForm button').tap();
    await phone.waitForFunction(()=>$('#conn').textContent==='Controller connected'&&!$('#phonePair').open);
    await phone.waitForFunction(()=>!$('#conflict').hidden,null,{timeout:3500});
    check(await phone.evaluate(()=>isDirty()&&cur.DEADZONE==='26'&&parse(saved).DEADZONE==='12'),
      'warm re-pair signals a changed revision and preserves the open draft');
    await page.request.post('http://127.0.0.1:8765/api/profile?id=holiday',{data:'name=Holiday\n'});
    await phone.evaluate(()=>load('holiday',true));
    check(await phone.evaluate(async()=>{
      const original=window.fetch;let posts=0;
      window.fetch=(path,opt={})=>path.startsWith('/api/profile?')&&opt.method==='POST'?
        Promise.resolve(new Response('storage unavailable',{status:++posts===1?500:404})):original(path,opt);
      try{
        setSl('DEADZONE',21);
        for(let i=0;i<2;++i){
          if(await saveCurrent()||!isDirty()||$('#save').disabled||$('#rename').disabled||cur.DEADZONE!=='21')return false;
        }
        return posts===2;
      }finally{window.fetch=original}
    }),'transient storage failure or false POST 404 keeps an existing phone profile editable');
    check(await phone.evaluate(async()=>await saveCurrent()&&!isDirty()&&
      (await fetchProfile('/api/profile?id=holiday')).profile.DEADZONE==='21'),
      'explicit phone retry succeeds after the storage error clears');
    const rev=await phone.evaluate(()=>editorRevision);
    await page.request.post('http://127.0.0.1:8765/api/delete?id=holiday',{headers:{'X-Profile-Revision':rev}});
    check(await phone.evaluate(async()=>{
      await rejoinEditor();
      const reported=$('#pstate').textContent.includes('Deleted')&&$('#loadError').hidden&&
        !$('#conflict').hidden&&!$('#keepDraft').hidden&&$('#save').disabled&&$('#rename').disabled;
      setSl('DEADZONE',31);
      return reported&&!await saveCurrent()&&cur.DEADZONE==='31'&&isDirty()&&!profiles.some(p=>p.id===editing);
    }),'phone deletion shows export and blocks writes against a vanished profile');
    await phone.locator('#reloadSaved').click();
    await phone.locator('#guardCancel').click();
    check(await phone.evaluate(()=>editing==='holiday'&&cur.DEADZONE==='31'),'cancel keeps the deleted phone draft');
    await phone.locator('#reloadSaved').click();await phone.locator('#guardDiscard').click();
    await phone.waitForFunction(()=>editing==='default'&&!$('#save').disabled);
    await page.locator('#phoneOpen').click();
    await page.waitForFunction(()=>document.querySelector('#phoneNote').textContent==='Phone connected');
    await page.locator('#phoneStop').click();
    await phone.locator('#phonePair[open]').waitFor();
    check(!enabled&&!await page.locator('#phoneState').isVisible(),'turning off on PS5 revokes the phone editor');
    await page.locator('#phoneDialog form button').click();
  } finally {await mobile.close();await page.unroute('**/api/phone*')}
  await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{data:base});
  await page.reload();await page.waitForFunction(()=>saved!==''&&cur.A==='CROSS');
  // Audit regressions: hostile profiles never reach HTML attributes or prototypes.
  const auditFailures=[];
  const auditCheck=(ok,name)=>{if(ok)passed.push(name);else auditFailures.push(name)};
  const badImports=await page.evaluate(()=>{
    const before=fmt(cur),bad=[
      'A=CROSS" data-audit-injected="yes', 'A=CROSS+UNKNOWN',
      'UNKNOWN=CROSS\nA=CROSS', 'A.full=PS', 'SHIFT=QAM\nA=CROSS',
      '__proto__=CROSS\nA=CROSS', 'A.long=PS" autofocus="yes',
      'A.=CROSS', 'name=bad\0name\nA=CROSS'
    ];
    return bad.map(text=>{try{const next=mergeImportedProfile(cur,parse(text));cur=next;render();return false}
      catch(e){return fmt(cur)===before}finally{cur=parse(before);render()}});
  });
  badImports.forEach((ok,i)=>auditCheck(ok,'reject invalid imported identifier '+i));
  const domSafe=await page.evaluate(()=>{
    const original=cur.A;cur.A='CROSS" data-audit-injected="yes';render();
    const safe=!document.querySelector('[data-audit-injected]');cur.A=original;render();return safe;
  });
  auditCheck(domSafe,'rendering cannot create attributes from a corrupt binding');
  await view('steam','back');await source('L4').click();
  auditCheck(!await selected('L3'),'Shift modifier has no destination highlight');
  await view('steam','front');
  const flags=await page.evaluate(()=>{
    const a=mergeImportedProfile(cur,parse('A.turbo=1\nA.toggle=1\n'));
    const b=mergeImportedProfile(cur,parse('A.toggle=1\nA.turbo=1\n'));
    return [a['A.turbo']!=='1'&&a['A.toggle']==='1',b['A.turbo']!=='1'&&b['A.toggle']==='1'];
  });
  flags.forEach((ok,i)=>auditCheck(ok,'import Turbo/Toggle conflict normalized independent of order '+i));
  // Fixture saves through production sc2_profile_parse/format on the host.
  let profileGets=0;
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET'){
      profileGets++;await route.continue();
    }else await route.continue();
  });
  await page.evaluate(()=>{cur.DEADZONE='999';render()});
  await page.locator('#save').click();await page.waitForFunction(()=>!isDirty());
  auditCheck(profileGets>0&&await value('DEADZONE')==='40','Save reads and displays server canonical state');
  await page.unroute('**/api/profile?id=default');
  await page.evaluate(()=>{window.confirm=()=>true;cur.A='CROSS';render()});
  const importBefore=await page.evaluate(()=>fmt(cur));
  await page.locator('#impFile').setInputFiles({name:'hostile.ini',mimeType:'text/plain',buffer:Buffer.from('A=CROSS" data-audit-injected="yes\n')});
  await page.waitForFunction(()=>document.querySelector('#toast').textContent.startsWith('Import rejected:'));
  auditCheck(await page.evaluate(()=>fmt(cur))===importBefore&&!await page.locator('[data-audit-injected]').count(),'file import rejected atomically before rendering');
  // Successful POST plus failed GET must retain the unsaved draft and error.
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET')await route.fulfill({status:500,body:'injected readback failure'});
    else await route.continue();
  });
  await page.evaluate(()=>{cur.DEADZONE='22';render()});
  await page.locator('#save').click();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>isDirty()&&cur.DEADZONE==='22')&&(await page.locator('#toast').textContent()).startsWith('Save not confirmed:'),'failed readback cannot report Saved or discard draft');
  await page.unroute('**/api/profile?id=default');
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET')await route.fulfill({status:200,body:'name=truncated\nA=CROSS\n'});
    else await route.continue();
  });
  await page.locator('#save').click();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>isDirty()&&cur.DEADZONE==='22')&&(await page.locator('#toast').textContent()).includes('Incomplete profile'),'incomplete canonical readback is rejected without overwriting draft');
  await page.unroute('**/api/profile?id=default');
  await page.evaluate(()=>{cur.DEADZONE='23';render()});
  await page.locator('#revert').click();
  await page.waitForFunction(()=>!isDirty());
  auditCheck(await value('DEADZONE')==='22','undo after unconfirmed POST reloads the actual stored version');
  // Simulate a user editing while an actual canonical GET is pending.
  let releaseGet;const getGate=new Promise(resolve=>releaseGet=resolve);
  let getStarted;const getReady=new Promise(resolve=>getStarted=resolve);
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET'){getStarted();await getGate;await route.continue()}
    else await route.continue();
  });
  await page.evaluate(()=>{cur.DEADZONE='999';render()});await page.locator('#save').click();await getReady;
  await page.evaluate(()=>{cur.A='CIRCLE';render()});releaseGet();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>cur.A==='CIRCLE'&&isDirty()&&parse(saved).DEADZONE==='40'),'pending Save preserves newer edits and tracks the canonical saved snapshot');
  await page.unroute('**/api/profile?id=default');
  // A late save result for Default must not replace another opened profile.
  let releaseOther;const otherGate=new Promise(resolve=>releaseOther=resolve);
  let otherStarted;const otherReady=new Promise(resolve=>otherStarted=resolve);
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET'){otherStarted();await otherGate;await route.continue()}
    else await route.continue();
  });
  await page.locator('#save').click();await otherReady;
  await page.evaluate(()=>load('PPSA00001',true));releaseOther();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>editing==='PPSA00001'&&cur.A==='SQUARE'&&!isDirty()),'late save readback cannot replace a different profile');
  await page.unroute('**/api/profile?id=default');await page.evaluate(()=>load('default',true));
  const defaultPath='http://127.0.0.1:8765/api/profile?id=default';
  const writeOther=async()=>page.request.post(defaultPath,{data:'DEADZONE=24\n'});
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET')await writeOther();
    await route.continue();
  });
  await page.evaluate(()=>{cur.DEADZONE='17';render();return saveCurrent()});
  auditCheck(await page.evaluate(()=>!$('#conflict').hidden&&isDirty()&&cur.DEADZONE==='17'),'concurrent overwrite during readback preserves the draft');
  await page.unroute('**/api/profile?id=default');
  const staleRevision=await page.evaluate(()=>editorRevision);
  const retryRequests=[];
  const captureRetry=r=>{if(r.url()===defaultPath)retryRequests.push(r.method())};
  page.on('request',captureRetry);
  const retried=await page.evaluate(()=>saveCurrent());
  page.off('request',captureRetry);
  auditCheck(!retried&&retryRequests.join()==='GET','unresolved conflict rechecks without another POST');
  const stale=await page.request.post(defaultPath,{headers:{'X-Profile-Revision':staleRevision},data:'DEADZONE=17\n'});
  auditCheck(stale.status()===409,'server rejects the stale write even if a client tries it');
  auditCheck((await (await page.request.get(defaultPath)).text()).includes('DEADZONE=24'),'stale retry cannot overwrite another editor');
  await page.evaluate(()=>load('default',true));
  await page.route('**/api/profiles?*',r=>r.fulfill({status:500,body:'unavailable'}));
  await page.reload();await page.waitForFunction(()=>saved!==''&&!$('#listError').hidden);
  auditCheck(await page.evaluate(()=>editing==='default'&&cur.DEADZONE==='24'),'list failure still loads Default');
  await page.unroute('**/api/profiles?*');
  await page.evaluate(()=>{cur.DEADZONE='18';render();return refreshList()});
  auditCheck(await page.evaluate(()=>$('#listError').hidden&&profiles.length>=2&&cur.DEADZONE==='18'&&isDirty()),'retry restores the list without replacing drafts');
  await page.evaluate(()=>load('default',true));
  // Production POST merges into the previous profile. Missing optional fields
  // must be transmitted as explicit tombstones to persist an editor clear.
  await page.evaluate(()=>{window.confirm=()=>true;cur['B.long']='PS';cur['B.toggle']='1';cur['B.turbo']='1';cur['LT.full']='L1';render()});
  await page.locator('#save').click();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>cur['B.toggle']==='1'&&cur['B.turbo']!=='1'),'Save applies the shared Turbo/Toggle validation');
  await page.locator('#impFile').setInputFiles({name:'clear.ini',mimeType:'text/plain',buffer:Buffer.from('B=CIRCLE\nB.long=NONE\nB.toggle=0\nB.turbo=0\nLT.full=NONE\n')});
  await page.waitForFunction(()=>cur['B.long']===undefined);
  await page.locator('#save').click();await page.waitForFunction(()=>!saving);
  auditCheck(await page.evaluate(()=>!cur['B.long']&&!cur['B.toggle']&&!cur['B.turbo']&&!cur['LT.full']),'Save persists cleared activators and flags through the production merge parser');
  const overlap = (svg, selector) => {
    const screen = svg.getScreenCTM(), fromScreen = screen.inverse();
    const shapes = [...svg.querySelectorAll(selector)].map(g => {
      const shape = g.querySelector('.s'), toScreen = shape.getScreenCTM();
      const fromView = toScreen.inverse().multiply(screen);
      const bounds = shape.getBoundingClientRect();
      const start = new DOMPoint(bounds.left,bounds.top).matrixTransform(fromScreen);
      const end = new DOMPoint(bounds.right,bounds.bottom).matrixTransform(fromScreen);
      return {shape,fromView,start,end,key:g.dataset.out||g.dataset.k};
    });
    for (const [i,a] of shapes.entries()) for (const b of shapes.slice(i+1)) {
      for (let x=Math.max(a.start.x,b.start.x);x<Math.min(a.end.x,b.end.x);x+=2)
        for (let y=Math.max(a.start.y,b.start.y);y<Math.min(a.end.y,b.end.y);y+=2) {
          const point = new DOMPoint(x,y);
          if (a.shape.isPointInFill(point.matrixTransform(a.fromView)) &&
              b.shape.isPointInFill(point.matrixTransform(b.fromView))) return a.key+'/'+b.key;
        }
    }
    return null;
  };
  for (const v of ['front','back']) {
    await view('steam',v);
    const result=await page.locator('#steamStage svg:not([hidden])').evaluate(overlap,'.ctl');
    auditCheck(!result,'all Steam control fills disjoint '+v+' (overlap: '+result+')');
  }
  await view('steam','front');
  // Probe visible edges and the surrounding plastic in artwork coordinates.
  for (const [v,points] of [
    ['front',[[625,244,'TOUCHPAD'],[260,418,'UP'],[228,446,'LEFT'],
      [625,572,'PS'],[993,570,'CROSS'],[907,483,'SQUARE'],[1078,483,'CIRCLE'],
      [589,579,null],[338,288,null]]],
    ['back',[[990,250,'L1'],[974,274,'L2'],[1010,390,null],[1025,245,null],
      [260,250,'R1'],[270,274,'R2'],[250,390,null],[225,245,null]]]
  ]){
    await view('dual',v);
    const hits=await page.locator('#dualStage svg:not([hidden])').evaluate((svg,points)=>{
      const matrix=svg.getScreenCTM();
      const shapes=[...svg.querySelectorAll('.destination')].map(g=>{
        const shape=g.querySelector('.s');
        return {key:g.dataset.out,shape,inverse:shape.getScreenCTM().inverse()};
      });
      return points.map(([x,y])=>{
        const point=new DOMPoint(x,y).matrixTransform(matrix);
        return shapes.filter(({shape,inverse})=>shape.isPointInFill(point.matrixTransform(inverse))).map(s=>s.key);
      });
    },points);
    points.forEach(([x,y,key],i)=>auditCheck(hits[i].join(',')===(key||''),
      'artwork edge '+v+' at '+x+','+y+' uses '+(key||'no output')+' (got '+hits[i].join(',')+')'));
  }
  await view('dual','front');
  // Exercise real touches near the physical bumper/trigger seams.
  const auditTouch=await page.context().browser().newContext({viewport:{width:390,height:844},isMobile:true,hasTouch:true});
  try{
    const tp=await auditTouch.newPage();await tp.goto('http://127.0.0.1:8765/#remap/profile=default/buttons');
    await tp.waitForFunction(()=>saved!=='');await tp.locator('#steamStage svg:not([hidden]) .ctl[data-k="A"]').tap();await tp.locator('#cancel').tap();
    for(const key of ['VIEW','MENU','B','A']){
      const shape=tp.locator('#steamStage svg:not([hidden]) .ctl[data-k="'+key+'"] .s');
      await shape.scrollIntoViewIfNeeded();
      const rect=await shape.boundingBox();
      const side=key==='B';
      await tp.touchscreen.tap(side?rect.x+rect.width+6:rect.x+rect.width/2,
        side?rect.y+rect.height/2:key==='A'?rect.y+rect.height+6:rect.y-6);
      auditCheck(await tp.evaluate(key=>sheetKey===key,key),'nearest Steam touch target outside '+key);
      if(await tp.locator('#sheet.show').count())await tp.locator('#cancel').tap();
    }
    await tp.locator('#steamStage svg:not([hidden]) .ctl[data-k="A"]').tap();await tp.locator('#cancel').tap();
    await tp.locator('#dualStage').scrollIntoViewIfNeeded();
    for(const width of [390,768]){
      await tp.setViewportSize({width,height:844});
      for(const [v,points] of [
        ['front',[[260,418,'UP'],[228,446,'LEFT'],[625,244,'TOUCHPAD'],[1078,483,'CIRCLE']]],
        ['back',[[980,250,'L1'],[975,268,'L2'],[274,249,'R1'],[279,270,'R2'],
          [977,256,'L1'],[272,254,'R1']]]
      ]){
        await tp.locator('.viewswitch[data-controller="dual"] [data-view="'+v+'"]').tap();
        await tp.locator('#dualStage').scrollIntoViewIfNeeded();
        const result=await tp.locator('#dualStage svg:not([hidden])').evaluate(overlap,'.destination');
        auditCheck(!result,'all DualSense output fills disjoint '+v+':'+width+' (overlap: '+result+')');
        for(const [x,y,key] of points){
          const point=await tp.evaluate(([x,y])=>new DOMPoint(x,y).matrixTransform(document.querySelector('#dualStage svg:not([hidden])').getScreenCTM()).toJSON(),[x,y]);
          await tp.touchscreen.tap(point.x,point.y);
          auditCheck(await tp.evaluate(key=>sheetKey==='A'&&draft[''].has(key),key),'touch '+v+':'+width+' at '+x+','+y+' chooses '+key);
          if(await tp.locator('#sheet.show').count())await tp.locator('#cancel').tap();
        }
      }
    }
  }finally{await auditTouch.close()}
  if(auditFailures.length)throw new Error('Audit regressions: '+auditFailures.join('; '));
  await page.request.post('http://127.0.0.1:8765/api/profile?id=default',{headers:{Authorization:'Bearer preview-only'},data:base});
  await page.reload();await page.waitForFunction(()=>saved!==''&&cur.A==='CROSS');
  check(await page.locator('#dualStage svg[data-view=front] :is([data-out=L1],[data-out=R1],[data-out=L2],[data-out=R2])').count()===0,
    'shoulder hotspots are not drawn on the front view');
  for (const [device,stage,attribute,keys] of [
    ['steam','#steamStage','data-k',['LB','RB','LT','RT','L4','R4']],
    ['dual','#dualStage','data-out',['L1','R1','L2','R2']]
  ]){
    await view(device,'back');
    const boxes=await page.locator(stage+' svg:not([hidden])').evaluate((svg,{attribute,keys})=>
      keys.map(key=>{
        const {x,y}=svg.querySelector(`[${attribute}=${key}] .s`).getBBox();
        return {x,y};
      }),{attribute,keys});
    check(boxes.every((b,i)=>i%2!==0||b.x>boxes[i+1].x),device+' physical left is on the right in back view');
    check(boxes[0].y<boxes[2].y&&boxes[1].y<boxes[3].y,device+' bumpers sit above triggers in back view');
    await view(device,'front');
  }
  const decoded = await page.evaluate(async () => {
    const result = [];
    for (const device of ['steam', 'dual']) for (const view of ['front', 'back']) {
      const v = SHAPES[device][view], image = new Image();
      image.src = v.img; await image.decode();
      result.push({device,view,width:image.naturalWidth,height:image.naturalHeight,iw:v.iw,ih:v.ih});
    }
    return result;
  });
  check(decoded.length === 4 && decoded.every(i => i.width > 0 && i.height > 0), 'four embedded WebPs decode');
  check(decoded.some(i => i.width !== i.iw || i.height !== i.ih), 'logical reference dimensions preserved independently of pixels');
  check(await page.locator('#steamStage svg:not([hidden])').count() === 1, 'one source view visible');
  check(await page.locator('#dualStage svg:not([hidden])').count() === 1, 'one output view visible');
  check(await page.locator('.assignment-list .row').count() === 24, 'all 24 inputs listed');
  await view('steam','back');
  await source('L4').click();
  check(await page.locator('#sheet.show').count()===0&&await page.locator('.assignment-list .row[data-k="L4"]').textContent().then(t=>t.includes('Shift modifier')&&!t.includes('L3')),'Shift input shown only as a modifier, with no phantom action');
  check((await page.locator('#toast').textContent()).includes('choose another Shift button'),'Shift modifier explains why its editor is unavailable');
  await view('steam','front');
  await source('A').click();await page.locator('#sheet.show').waitFor();
  const outputGroups=await page.locator('#pick .pick-group h4').allTextContents();
  check(outputGroups.join('|')==='Face buttons|D-pad|Shoulders & triggers|Sticks|System|Touchpad|SteamController-PS5 actions','output actions grouped by function');
  check((await picker('CROSS').innerText()).trim()==='✕'&&await picker('CROSS').getAttribute('aria-label')==='Cross (✕)','face labels use symbols visually and descriptive accessible names');
  await page.locator('#cancel').click();
  check((await page.locator('#dualHint').textContent()).includes('A selected'),'DualSense instructions follow the selected Steam input');
  await page.locator('#dualStage .destination[data-out="CIRCLE"]').click();
  check(await page.locator('#sheet.show').count()===1&&await page.evaluate(()=>sheetKey==='A'&&draft[''].has('CIRCLE')),'DualSense tap stages the selected output for confirmation');
  check((await page.locator('#actHelp').textContent()).includes('staged; choose Done to apply or Cancel to discard'),'direct output assignment explains the confirmation step');
  await page.locator('#cancel').click();
  check(await value('A')==='CROSS','Cancel discards a staged DualSense output');
  await page.evaluate(()=>{cur.B='CIRCLE';cur['A.long']='PS';cur['B.double']='R1';cur.DEADZONE='23';render();window.confirm=()=>true});
  await page.locator('#impFile').setInputFiles({name:'partial.ini',mimeType:'text/plain',buffer:Buffer.from('A=SQUARE\nA.long=NONE\n')});
  await page.waitForFunction(()=>cur.A==='SQUARE'&&cur['A.long']===undefined);
  check(await value('B')==='CIRCLE'&&await value('B.double')==='R1'&&await value('DEADZONE')==='23','profile import merges supplied keys and preserves omitted settings');
  check(!await page.locator('.assignment-list .row[data-k="A"]').textContent().then(t=>t.includes('Long:')),'NONE activator is normalized and not shown as a phantom');
  await page.evaluate(()=>{cur=parse(saved);render()});
  await page.reload();await page.waitForFunction(()=>saved!==''&&cur.A==='CROSS');
  await page.evaluate(()=>{cur.SHIFT='NONE';render()});
  // Every remappable input must open the production editor at its physical hit area.
  for (const v of ['front','back']) {
    await view('steam', v);
    const keys = await page.locator('#steamStage svg:not([hidden]) .ctl').evaluateAll(gs => gs.map(g => g.dataset.k));
    for (const k of keys) {
      if (k === 'QAM') continue;
      await open(k);
      check(await page.evaluate(k => sheetKey === k, k), 'physical source hotspot ' + v + ':' + k);
      await page.locator('#cancel').click();
    }
  }
  await view('steam', 'front');
  check(await source('QAM').getAttribute('aria-disabled') === 'true', 'QAM marked non-remappable');
  const qam = await source('QAM').boundingBox();
  await page.mouse.click(qam.x + qam.width / 2, qam.y + qam.height / 2);
  check(await page.locator('#sheet.show').count() === 0 && await value('QAM') === 'NONE', 'QAM reserved, never enters editor');
  await open('A');
  check(await selected('CROSS'), 'current destination highlighted on open');
  await page.locator('#clear').click();
  for (const k of ['CROSS','CIRCLE','SQUARE','TRIANGLE','L1','R1','L2','R2','L3','R3','UP','DOWN','LEFT','RIGHT','OPTIONS','CREATE','PS','TOUCHPAD']) {
    await picker(k).click();
    check(await selected(k), 'output highlighted ' + k);
    await picker(k).click();
  }
  for(const v of ['front','back']){
    await view('sheet',v);
    const keys = await page.locator('#sheetDual svg:not([hidden]) .destination').evaluateAll(gs=>gs.map(g=>g.dataset.out));
    for(const k of keys){
      const spot = page.locator(`#sheetDual svg:not([hidden]) .destination[data-out="${k}"]`);
      // A curved bumper's bounding-box center can fall below its painted face.
      const bumper = {L1:[990,250], R1:[260,250]}[k];
      const click = async () => {
        if (!bumper) return spot.click();
        const point = await spot.evaluate((g,[x,y]) =>
          new DOMPoint(x,y).matrixTransform(g.ownerSVGElement.getScreenCTM()).toJSON(),bumper);
        return page.mouse.click(point.x,point.y);
      };
      await click();
      check(await page.evaluate(k=>draft[act].has(k),k),'physical output hotspot '+v+':'+k);
      await click();
    }
  }
  await view('sheet','front');
  await picker('L1').click(); await picker('R1').click();
  check(await selected('L1') && await selected('R1'), 'multi output draft highlights both shoulders');
  await page.locator('#cancel').click();
  check(await value('A') === 'CROSS' && await selected('CROSS') && !await selected('L1'), 'Cancel restores saved assignment and highlight');
  await page.locator('#shiftSel').selectOption('L4');
  await open('A'); await page.locator('#clear').click();
  await picker('L1').click(); await picker('R1').click();
  await page.locator('#actTabs [data-a=".long"]').click(); await picker('PS').click();
  await page.locator('#actTabs [data-a=".double"]').click(); await picker('CIRCLE').click();
  await page.locator('#actTabs [data-a=".shift"]').click(); await picker('TOUCHPAD').click();
  await page.locator('#actTabs [data-a=""]').click();
  await page.locator('#optTurbo').check(); await page.locator('#optToggle').check();
  check(!await page.locator('#optTurbo').isChecked(), 'Turbo / Toggle mutual exclusion preserved');
  await page.locator('#done').click();
  check(await value('A') === 'L1+R1' && await selected('L1') && await selected('R1'), 'Done applies combo with persistent highlight');
  check(await value('A.long') === 'PS' && await value('A.double') === 'CIRCLE' && await value('A.shift') === 'TOUCHPAD' && await value('A.toggle') === '1', 'Long Double Shift Toggle preserved');
  await view('steam', 'back'); await open('LT');
  await page.locator('#actTabs [data-a=".full"]').click(); await picker('L1').click();
  await page.locator('#done').click(); check(await value('LT.full') === 'L1', 'Full Pull preserved');
  await open('L5'); await page.locator('#cancel').click();
  check(await selected('L1') && await selected('R1'), 'back grip combo maps shared output IDs');
  await view('dual', 'back');
  const back = await page.locator('#dualStage svg:not([hidden]) .destination').evaluateAll(gs => gs.map(g => ({key:g.dataset.out,x:g.getBBox().x})));
  check(back.find(g=>g.key==='L2').x > back.find(g=>g.key==='R2').x, 'back-view physical left / right correct');
  await view('steam','front');await view('dual','front');
  // Keyboard opens editor and Escape preserves bindings and returns focus.
  await source('L3').focus(); await page.keyboard.press('Enter');
  await page.locator('#sheet.show').waitFor();
  await page.keyboard.press('Escape');
  check(await page.evaluate(() => document.activeElement.dataset.k === 'L3'), 'keyboard Enter Escape and focus return');
  await source('R3').focus();await page.keyboard.press('Space');await page.locator('#sheet.show').waitFor();
  await page.locator('#done').focus();await page.keyboard.press('Tab');
  check(await page.evaluate(()=>document.activeElement.closest('#sheet')!==null),'modal Tab focus stays inside dialog');
  await page.keyboard.press('Escape');
  check(await value('L3') === 'L3' && await value('R3') === 'R3', 'stick clicks retain independent digital IDs');
  await source('A').hover();
  check(await page.locator('#steamHint').textContent() === 'A → L1 + R1', 'hover hint preserves selected mapping ribbon');
  const response = page.waitForResponse(r => r.url().includes('/api/profile?') && r.request().method() === 'POST');
  await page.locator('#save').click();const r = await response;
  check(r.status() === 200 && !r.request().headers().authorization && r.request().postData().includes('A=L1+R1'), 'profile save uses local-only API and INI');
  await page.waitForFunction(() => !isDirty());
  await page.reload();await page.waitForFunction(() => saved !== '');
  check(await value('A') === 'L1+R1' && await value('LT.full') === 'L1', 'save reload retains bindings and activators');
  await page.locator('#prof').selectOption('PPSA00001'); await page.waitForFunction(() => editing === 'PPSA00001' && cur.A === 'SQUARE');
  await open('A'); await page.locator('#cancel').click();
  check(await selected('SQUARE') && !await selected('L1'), 'profile load refreshes mapping and highlights');
  await page.locator('#prof').selectOption('default'); await page.waitForFunction(() => editing === 'default' && cur.A === 'L1+R1');
  await view('steam','back'); await open('L5'); await page.locator('#cancel').click();
  await view('dual','back');
  await page.locator('#sec-buttons').scrollIntoViewIfNeeded();
  await page.screenshot({path:'output/playwright/remap-desktop-back.png'});
  await view('steam','front');await view('dual','front');
  await open('A');await page.locator('#cancel').click();
  await page.locator('#sec-buttons').scrollIntoViewIfNeeded();
  await page.screenshot({path:'output/playwright/remap-desktop.png'});
  await open('A'); await page.screenshot({path:'output/playwright/remap-editor.png'}); await page.locator('#cancel').click();
  // Two screen widths, actual layout metrics and same SVG coordinate transforms.
  for (const width of [768,390]) {
    await page.setViewportSize({width,height:1100});await page.locator('#sec-buttons').scrollIntoViewIfNeeded();
    const layout = await page.locator('.controller-pair').evaluate(el => {
      const [a,b] = [...el.children].map(e=>e.getBoundingClientRect());
      return {ax:a.x,ay:a.y,bx:b.x,by:b.y,overflow:document.documentElement.scrollWidth>innerWidth};
    });
    check(!layout.overflow, 'no horizontal overflow at ' + width + ': ' + JSON.stringify(layout));
    if(width===768){
      // Wider system font metrics must not push navigation/status off screen.
      await page.locator('header').evaluate(e=>e.style.fontSize='24px');
      const head=await page.locator('.head').evaluate(e=>({width:innerWidth,scroll:document.documentElement.scrollWidth,items:[...e.children].map(c=>{const r=c.getBoundingClientRect();return {left:r.left,right:r.right}})}));
      check(head.scroll<=head.width,'wide-font header has no overflow: '+JSON.stringify(head));
      check(head.items.every(r=>r.left>=0&&r.right<=head.width),'all header controls remain reachable with wide fonts');
      await page.locator('header').evaluate(e=>e.style.fontSize='');
    }
    if(width===390)check(layout.by > layout.ay && Math.abs(layout.ax-layout.bx)<1, 'mobile controllers stack vertically');
    await open('A');check(await page.evaluate(()=>sheetKey==='A'), 'aligned clickable hotspot after resize ' + width);await page.locator('#cancel').click();
  }
  await page.locator('.controller-workspace').screenshot({path:'output/playwright/remap-mobile.png'});
  const touchContext = await page.context().browser().newContext({viewport:{width:390,height:844},isMobile:true,hasTouch:true,deviceScaleFactor:2});
  try{
    const touchPage = await touchContext.newPage();
    await touchPage.goto('http://127.0.0.1:8765/#remap/profile=default/buttons');await touchPage.waitForFunction(()=>saved!=='');
    check(await touchPage.evaluate(()=>matchMedia('(pointer: coarse)').matches),'touch browser exposes coarse-pointer targets');
    await touchPage.locator('#steamStage svg:not([hidden]) .ctl[data-k="A"]').tap();
    check(await touchPage.locator('#sheet.show').count()===1,'touch tap opens production editor');
    await touchPage.waitForFunction(()=>document.querySelector('#sheetScrollHint').textContent.includes('below'));
    check(await touchPage.locator('#sheetScrollHint').isVisible()&&(await touchPage.locator('#sheetScrollHint').textContent()).includes('below'),'mobile editor indicates more output groups below');
    await touchPage.locator('#pick .g-PB_GYRO_TOGGLE').scrollIntoViewIfNeeded();
    check(await touchPage.locator('#pick .g-PB_GYRO_TOGGLE').isVisible(),'last internal action reachable in mobile dialog');
    await touchPage.locator('#pick .g-PB_GYRO_TOGGLE').tap();
    check(await touchPage.evaluate(()=>draft[''].has('PB_GYRO_TOGGLE')),'last mobile output action selectable');
    await touchPage.locator('#pick .g-CROSS').tap();await touchPage.locator('#cancel').tap();
    check(await touchPage.evaluate(()=>cur.A==='L1+R1'),'touch Cancel retains assignment');
    await touchPage.locator('#dualStage').scrollIntoViewIfNeeded();
    const circleBox=await touchPage.locator('#dualStage svg:not([hidden]) .destination[data-out="CIRCLE"]').boundingBox();
    await touchPage.touchscreen.tap(circleBox.x+circleBox.width+13,circleBox.y+circleBox.height/2);
    const touchAssignment=await touchPage.evaluate(()=>({coarse:matchMedia('(pointer: coarse)').matches,selectedKey,sheetKey,act,circleStaged:draft?.['']?.has('CIRCLE')||false,rect:document.querySelector('#dualStage svg:not([hidden]) .destination[data-out="CIRCLE"]').getBoundingClientRect().toJSON()}));
    check(await touchPage.locator('#sheet.show').count()===1&&touchAssignment.circleStaged,'enlarged touch target stages a nearby DualSense output '+JSON.stringify(touchAssignment));
    await touchPage.locator('#cancel').tap();
    await touchPage.locator('.viewswitch[data-controller="steam"] [data-view="back"]').tap();
    await touchPage.locator('#steamStage svg:not([hidden]) .ctl[data-k="L5"]').tap();
    check(await touchPage.evaluate(()=>sheetKey==='L5'),'touch back grip maps physical left input');
    await touchPage.locator('#cancel').tap();
  }finally{await touchContext.close()}
  await page.setViewportSize({width:1440,height:1050});
  await page.locator('[data-tab="games"]').click();check(await page.locator('#tab-games').isVisible(), 'Games navigation still works');
  await page.locator('[data-tab="help"]').click();check(await page.locator('#tab-help').isVisible(), 'Settings navigation still works');
  check(await page.evaluate(()=>{
    try{serverProfile(profileWrite(cur).replace(/^MOTION=.*\n/m,''));return false}catch(e){return e.message.includes('Incomplete')}
  }),'canonical readback requires settings as well as all base bindings');
  const originalName=await page.evaluate(()=>cur.name);
  check(await page.evaluate(async()=>{cur.name='N'.repeat(60);render();return !await saveCurrent()&&!saving&&savePromise===null&&isDirty()}),'invalid Save returns failure and releases the shared Save operation');
  await page.evaluate(name=>{cur.name=name;cur.A='CROSS';render()},originalName);
  check(await page.evaluate(async()=>await saveCurrent()&&!saving&&savePromise===null&&!isDirty()),'valid Save succeeds after a validation failure');
  // Profile-operation regressions. Gates control actual browser responses.
  await page.evaluate(()=>{switchTab('remap')});
  const gateProfile=async(id,method='GET')=>{
    let release,ready;const active=[];
    const gate=new Promise(r=>release=r),started=new Promise(r=>ready=r);
    const pattern='**/api/'+(method==='DELETE'?'delete':'profile')+'?id='+id;
    await page.route(pattern,async route=>{
      if(route.request().method()!==(method==='DELETE'?'POST':method))return route.continue();
      let done;active.push(new Promise(r=>done=r));
      try{const response=await route.fetch();ready();await gate;await route.fulfill({response})}finally{done()}
    });
    return {started,release,remove:async()=>{await Promise.all(active);await page.unroute(pattern)}};
  };
  await page.evaluate(()=>load('default',true));
  const oldLoad=await gateProfile('PPSA00001');
  await page.evaluate(()=>{window.navOld=load('PPSA00001',true)});await oldLoad.started;
  await page.evaluate(()=>load('default',true));oldLoad.release();await page.evaluate(()=>window.navOld);await oldLoad.remove();
  check(await page.evaluate(()=>editing==='default'&&document.querySelector('#prof').value==='default'&&location.hash.includes('profile=default')),'reverse Load responses retain latest committed selection and hash');
  const draftLoad=await gateProfile('PPSA00001');
  await page.evaluate(()=>{window.navDraft=load('PPSA00001',true)});await draftLoad.started;
  await page.evaluate(()=>{cur.A='TRIANGLE';render()});draftLoad.release();await page.evaluate(()=>window.navDraft);await draftLoad.remove();
  check(await page.evaluate(()=>editing==='default'&&cur.A==='TRIANGLE'&&isDirty()),'late Load cannot overwrite a newer draft');
  await page.route('**/api/profile?id=PPSA00001',r=>r.fulfill({status:500,body:'injected load failure'}));
  await page.evaluate(()=>{window.navFailed=load('PPSA00001')});await page.locator('#profileGuard[open]').waitFor();
  await page.locator('#guardDiscard').click();await page.evaluate(()=>window.navFailed);
  check(await page.evaluate(()=>editing==='default'&&cur.A==='TRIANGLE'&&isDirty()&&document.querySelector('#prof').value==='default'),'failed authorized Load preserves dirty draft and selection');
  await page.unroute('**/api/profile?id=PPSA00001');
  await page.evaluate(()=>{window.navCancelled=load('PPSA00001')});await page.locator('#profileGuard[open]').waitFor();await page.keyboard.press('Escape');
  check(await page.evaluate(async()=>!await window.navCancelled&&editing==='default'&&cur.A==='TRIANGLE'),'Escape cancels profile navigation without changes');
  // Save failure through the explicit leave guard.
  await page.route('**/api/profile?id=default',async route=>route.request().method()==='POST'?route.fulfill({status:500,body:'injected save failure'}):route.continue());
  await page.evaluate(()=>{window.navSaveFailed=load('PPSA00001')});await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardSave').click();await page.evaluate(()=>window.navSaveFailed);
  check(await page.evaluate(()=>editing==='default'&&cur.A==='TRIANGLE'&&isDirty()),'failed Save in navigation guard retains draft');
  await page.unroute('**/api/profile?id=default');
  await page.evaluate(()=>{window.navSaveOK=load('PPSA00001')});await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardSave').click();await page.evaluate(()=>window.navSaveOK);
  check(await page.evaluate(()=>editing==='PPSA00001'&&!isDirty()),'Save and canonical confirmation authorize profile navigation');
  check((await page.request.get('http://127.0.0.1:8765/api/profile?id=default',{headers:{Authorization:'Bearer preview-only'}})).status()===200,'guard Save keeps default profile persisted');
  // A game-list cancel must precede the name prompt and any creation request.
  await page.evaluate(()=>{window.promptCount=0;window.prompt=()=>{window.promptCount++;return 'Created fixture'};cur.A='CIRCLE';render();switchTab('games')});
  await page.locator('#games button[data-id="PPSA00002"]').waitFor();
  await page.locator('#games button[data-id="PPSA00002"]').click();await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardCancel').click();
  check(await page.evaluate(()=>editing==='PPSA00001'&&cur.A==='CIRCLE'&&window.promptCount===0),'game-list creation Cancel preserves draft and never prompts name');
  check((await page.request.get('http://127.0.0.1:8765/api/profile?id=PPSA00002',{headers:{Authorization:'Bearer preview-only'}})).status()===404,'cancelled creation leaves no orphan profile');
  await page.route('**/api/status',r=>r.fulfill({status:200,body:JSON.stringify({connected:false,active:'default',inputs:0,title:'PPSA00002',title_name:'New game fixture'})}));
  await page.evaluate(()=>{status.title='PPSA00002';status.title_name='New game fixture';status.active='default';lastNow='';renderNow();switchTab('remap')});
  await page.locator('#nowAction').click();await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardCancel').click();
  check(await page.evaluate(()=>editing==='PPSA00001'&&cur.A==='CIRCLE'&&window.promptCount===0),'Now Playing shortcut uses the same unsaved-create guard');
  await page.unroute('**/api/status');
  await page.evaluate(()=>{window.navCreate= createFor('PPSA00002','New game')});await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardDiscard').click();await page.evaluate(()=>window.navCreate);
  check(await page.evaluate(()=>editing==='PPSA00002'&&cur.name==='Created fixture'&&!isDirty()&&window.promptCount===1),'Discard authorizes creation and commits the confirmed new profile');
  // Save pending while leaving: the explicit Save choice waits for confirmation.
  await page.evaluate(()=>{cur.A='SQUARE';render()});const pendingSave=await gateProfile('PPSA00002');
  await page.locator('#save').click();await pendingSave.started;
  await page.evaluate(()=>{window.navPendingSave=load('default')});await page.locator('#profileGuard[open]').waitFor();await page.locator('#guardSave').click();
  pendingSave.release();await page.evaluate(()=>window.navPendingSave);await pendingSave.remove();
  check(await page.evaluate(()=>editing==='default'&&!isDirty()),'pending Save can be confirmed before switching profile');
  // Returning to the same ID while old Save is pending must not update its new editor.
  await page.evaluate(()=>{cur.A='CROSS';render()});const saveReturn=await gateProfile('default');
  await page.locator('#save').click();await saveReturn.started;
  await page.evaluate(()=>load('PPSA00001',true));
  // Default GET is gated, so reload it after releasing the old confirmation.
  await page.evaluate(()=>{window.navReturn=load('default',true)});saveReturn.release();await page.evaluate(()=>window.navReturn);await page.waitForFunction(()=>!saving);await saveReturn.remove();
  check(await page.evaluate(()=>editing==='default'&&!isDirty()),'Save and reload of the same ID do not attach stale confirmation to a different editor');
  // Delete completes after a newer selection and draft are committed.
  await page.evaluate(()=>load('PPSA00002',true));const deletion=await gateProfile('PPSA00002','DELETE');
  await page.evaluate(()=>{window.confirm=()=>true;document.querySelector('#del').click()});await deletion.started;
  await page.evaluate(()=>load('default',true));await page.evaluate(()=>{cur.A='CIRCLE';render()});deletion.release();await deletion.remove();
  await page.waitForFunction(()=>!profiles.some(p=>p.id==='PPSA00002'));
  check(await page.evaluate(()=>editing==='default'&&cur.A==='CIRCLE'&&isDirty()),'delayed Delete cannot replace newer selection or draft');
  // Back/Forward invalidates an earlier load even when Back selects the current ID.
  await page.evaluate(()=>load('default',true));const historyLoad=await gateProfile('PPSA00001');
  await page.evaluate(()=>{history.pushState(null,'','#remap/profile=PPSA00001/buttons');dispatchEvent(new PopStateEvent('popstate'))});await historyLoad.started;
  const beforeBack=await page.evaluate(()=>navigationGeneration);
  await page.evaluate(()=>history.back());await page.waitForFunction(g=>navigationGeneration>g,beforeBack);
  await page.waitForFunction(()=>location.hash.includes('profile=default'));
  historyLoad.release();await historyLoad.remove();await page.waitForTimeout(100);
  check(await page.evaluate(()=>editing==='default'&&location.hash.includes('profile=default')),'Back cancels pending profile history load');
  await page.evaluate(()=>history.forward());await page.waitForFunction(()=>editing==='PPSA00001');
  check(await page.evaluate(()=>document.querySelector('#prof').value==='PPSA00001'&&location.hash.includes('profile=PPSA00001')),'Forward commits profile, dropdown and URL together');
  await page.evaluate(()=>load('default',true));
  // Tile installation is explicit, authenticated and reported without claiming hardware success.
  await page.evaluate(()=>{window.confirm=window.originalConfirm});
  const tilePosts=[];
  let exactStatus=500;
  await page.route('**/api/settings-tile',async route=>{
    const body=route.request().postData();
    tilePosts.push(body);
    check(route.request().method()==='POST','tile uses POST');
    check(!route.request().headers().authorization,'tile does not send a bearer credential');
    await new Promise(resolve=>setTimeout(resolve,250));
    const status=body==='INSTALL SCPS50001 ALLOW GLOBAL'?200:exactStatus;
    const message={500:'Fixture registration failure',503:'Registration already in progress.',409:'TitleDir unavailable',200:'Registration accepted; verify on console'};
    await route.fulfill({status,contentType:'text/plain',body:message[status]});
  });
  await page.locator('[data-tab="help"]').click();await page.locator('[data-sec="tile"]').first().click();
  check(tilePosts.length===0,'opening settings does not install a tile');
  check((await page.locator('#tileStatus').textContent()).includes('If supported'),'tile status does not claim confirmed registration');
  page.once('dialog',dialog=>dialog.dismiss());await page.locator('#tileInstall').click();
  check(tilePosts.length===0,'cancelled tile confirmation has no side effects');
  page.once('dialog',dialog=>dialog.accept());await page.locator('#tileInstall').click();
  check(await page.locator('#tileInstall').isDisabled(),'tile button blocks duplicate pending requests');
  await page.waitForFunction(()=>document.querySelector('#tileStatus').textContent.includes('Fixture registration failure'));
  check(!await page.locator('#tileInstall').isDisabled(),'failed tile request permits retry');
  check(tilePosts.join() === 'INSTALL SCPS50001','platform failure keeps the request scoped to the tile');
  exactStatus=200;page.once('dialog',dialog=>dialog.accept());await page.locator('#tileInstall').click();
  await page.waitForFunction(()=>document.querySelector('#tileStatus').textContent.includes('verify on console'));
  check(tilePosts.length===2&&tilePosts[1]==='INSTALL SCPS50001','tile retry is explicit');

  exactStatus=503;page.once('dialog',dialog=>dialog.accept());await page.locator('#tileInstall').click();
  await page.waitForFunction(()=>!$('#tileInstall').disabled);
  check(tilePosts.length===3&&tilePosts[2]==='INSTALL SCPS50001'&&
    await page.locator('#tileStatus').textContent()==='Registration already in progress.',
    'busy installer is reported without a failure claim or global fallback');

  exactStatus=409;
  for(const acceptFallback of [false,true]){
    const before=tilePosts.length;
    let dialogs=0;
    const handleConfirmation=async dialog=>{
      dialogs++;
      if(dialogs===1){await dialog.accept();return}
      check(tilePosts.length===before+1&&tilePosts[before]==='INSTALL SCPS50001','global consent follows an exact-title request');
      check(dialog.message().includes('other applications staged in /user/app'),'global consent explains which applications may be affected');
      if(acceptFallback)await dialog.accept();
      else await dialog.dismiss();
    };
    page.on('dialog',handleConfirmation);
    await page.locator('#tileInstall').click();
    await page.waitForFunction(accepted=>document.querySelector('#tileStatus').textContent.includes(accepted?'verify on console':'canceled'),acceptFallback);
    page.off('dialog',handleConfirmation);
    check(dialogs===2,'global installation prompts separately');
    check(tilePosts.length===before+(acceptFallback?2:1),'only accepting the second dialog sends the global request');
    if(acceptFallback)check(tilePosts[before+1]==='INSTALL SCPS50001 ALLOW GLOBAL','global fallback POST carries explicit consent');
  }
  await page.unroute('**/api/settings-tile');
  // First-run console browser: no code, credential or pairing modal.
  const local = await page.context().newPage();
  let statusSeen=0, statusHadAuth=false;
  await local.route('**/api/status',async route=>{
    statusSeen++; statusHadAuth ||= !!route.request().headers().authorization;
    await route.continue();
  });
  await local.setViewportSize({width:390,height:844});
  await local.addInitScript(()=>{sessionStorage.removeItem('pb.webuiToken');window.prompt=()=>{throw new Error('Credential prompt forbidden')}});
  await local.goto('http://127.0.0.1:8765/');await local.waitForFunction(()=>saved!==''&&profiles.length>0);
  check(await local.locator('#steamStage svg').count()===2,'console starts with controller artwork');
  check(await local.locator('#pairing').count()===0,'first launch has no pairing dialog');
  check(await local.locator('#pairCode').count()===0,'first launch has no code input');
  check(await local.locator('#pairAnother').count()===0,'there is no code-refresh button');
  check(await local.evaluate(()=>document.documentElement.scrollWidth<=390),'console-sized viewport fits');
  check(statusSeen>0 && !statusHadAuth,'status loads without credentials');
  check(await local.evaluate(()=>sessionStorage.getItem('pb.webuiToken')===null),'no browser credential is stored');
  check((await local.locator('#conn').textContent())==='Controller not connected','controller state remains useful');
  check(await local.locator('#prof').count()===1,'profile selector remains available');
  check(await local.locator('[data-tab="help"]').count()===1,'settings remains available');
  await local.reload();await local.waitForFunction(()=>saved!=='');
  check(await local.locator('#pairing').count()===0,'reload does not require pairing');
  await local.evaluate(()=>{cur.A='CIRCLE';render()});
  check(await local.evaluate(()=>cur.A==='CIRCLE'&&isDirty()),'local mapping remains editable');
  await local.unroute('**/api/status');
  await local.route('**/api/status',route=>route.fulfill({json:{connected:1,title:'TEST',title_name:'Active game',active:'default',
    inputs:3,gyro:{wanted:1,imu:1,active:1,grips:3,cal:1},haptics:1,hap:{method:0,via:1,sent:1,q:0,fail:0,drop:2,err:0,out:1}}}));
  await local.waitForFunction(()=>$('#nowTitle').textContent==='Active game'&&document.querySelector('.ctl.live'));
  check(await local.evaluate(()=>$('#hapVia').value==='0'&&$('#hapDiag').textContent.includes('interrupt OUT')&&$('#hapDiag').textContent.includes('dropped 2')),'Auto retained with last OUT, no preceding pulse and two drops');
  let hapRequests=[];
  await local.route('**/api/haptic?*',route=>{hapRequests.push(route.request().url());return route.fulfill({body:'queued'})});
  await local.evaluate(()=>document.querySelector('[data-hap="rumble"]').click());
  await local.waitForFunction(()=>$('#toast').textContent.includes('Queued'));
  check(hapRequests[0].includes('via=0'),'subsequent Rumble stays automatic and reports queue admission only');
  await local.unroute('**/api/status');
  await local.route('**/api/status',route=>route.abort());
  await local.waitForFunction(()=>document.querySelector('#conn').textContent==='Backend offline');
  check(await local.evaluate(()=>!document.querySelector('.live')&&!$('#gyroMeter').classList.contains('on')&&
    !$('#nowTitle').textContent.includes('Active game')&&!$('#hapDiag').textContent.includes('interrupt OUT')),'offline clears live controls, gyro, game and haptic readings');
  check(await local.evaluate(()=>cur.A==='CIRCLE'&&isDirty()),'offline status preserves an unsaved draft');
  await local.unroute('**/api/status');
  await local.waitForFunction(()=>document.querySelector('#conn').textContent==='Controller not connected');
  check(await local.evaluate(()=>cur.A==='CIRCLE'&&isDirty()),'reconnect preserves the draft');
  check(await local.locator('#pairing').count()===0,'reconnect never opens a pairing dialog');
  await local.evaluate(()=>{cur=parse(saved);render()});await local.close();
  // Game metadata must remain literal text in bridge diagnostics.
  await page.route('**/api/bridge',route=>route.fulfill({status:200,body:JSON.stringify({title:'PPSA00001',state:3,result:2,scan:0})}));
  const safeBridge=await page.evaluate(async()=>{
    games=[{id:'PPSA00001',name:'<img data-audit-title="injected">'}];lastBridge='';await paintBridge();
    return !document.querySelector('[data-audit-title]')&&document.querySelector('#bridgeOut').textContent.includes('<img data-audit-title="injected">');
  });
  check(safeBridge,'bridge game titles cannot create HTML elements');await page.unroute('**/api/bridge');
  // Icons use the same authenticated fetch path, then only local blob URLs.
  let iconBearer=false;
  await page.route('**/api/icon?*',async route=>{iconBearer=!!route.request().headers().authorization;await route.continue()});
  await page.evaluate(async()=>{clearIconUrls();await refreshGames();switchTab("games")});
  await page.waitForFunction(()=>Array.from(document.querySelectorAll('#games img')).some(img=>img.src.startsWith('blob:')&&img.naturalWidth===1));
  check(!iconBearer,'game icon request needs no credential on loopback');
  check(await page.evaluate(()=>!Array.from(document.querySelectorAll('img')).some(img=>img.getAttribute('src')?.startsWith('/api/icon'))),'protected icon URLs are never assigned directly to native images');
  await page.unroute('**/api/icon?*');await page.evaluate(()=>switchTab('remap'));
  // Only a corrupt server Default offers explicit recovery, with auth and confirmation.
  await page.evaluate(()=>{cur=parse(saved);render()});
  let recovered=false,recoveryAuthenticated=false;
  await page.route('**/api/profile?id=default',async route=>{
    if(route.request().method()==='GET'&&!recovered)await route.fulfill({status:500,body:'corrupt stored profile'});
    else await route.continue();
  });
  await page.route('**/api/recover-default',async route=>{recoveryAuthenticated=!!route.request().headers().authorization;recovered=true;await route.fulfill({status:200,body:'OK'})});
  await page.evaluate(()=>load('default',true));
  check(await page.locator('#profileRecovery').isVisible(),'corrupt Default presents an explicit recovery control');
  await page.evaluate(()=>window.confirm=()=>false);await page.locator('#recoverDefault').click();
  check(!recovered,'canceling corrupt Default recovery makes no mutation');
  await page.evaluate(()=>window.confirm=()=>true);await page.locator('#recoverDefault').click();
  await page.waitForFunction(()=>document.querySelector('#profileRecovery').hidden);
  check(!recoveryAuthenticated,'Default recovery uses the loopback mutation API');
  check(await page.evaluate(()=>editing==='default'&&!isDirty()),'Default recovery confirms canonical saved readback');
  await page.unroute('**/api/profile?id=default');await page.unroute('**/api/recover-default');
  // Diagnostic export: authenticated bounded text, failures retain retry control.
  await page.evaluate(()=>{switchTab('help');goSec('diagnostics',true)});
  const applicationVersion=await page.evaluate(()=>APPLICATION_VERSION);
  let diagnosticAuth=false;
  await page.route('**/api/diagnostics',route=>{
    diagnosticAuth=!!route.request().headers().authorization;
    return route.fulfill({status:200,contentType:'text/plain',body:`SteamController-PS5 diagnostic report\nVersion: ${applicationVersion}\nNo controller detected.\n`});
  });
  await page.locator('#diagnosticsDownload').click();
  await page.locator('#saveReport').waitFor();
  const diagnosticDownload=page.waitForEvent('download');
  await page.locator('#saveReport').click();
  const downloadedReport=await diagnosticDownload;
  check(downloadedReport.suggestedFilename()===`SteamController-PS5-Diagnostics-${applicationVersion}.txt`,'diagnostic export uses versioned text filename');
  check(!diagnosticAuth,'diagnostic export uses the loopback API');
  await page.waitForFunction(()=>document.querySelector('#diagnosticsStatus').textContent.includes('Report shown'));
  check(await page.locator('#diagnosticsStatus').textContent().then(t=>t.includes('Review')),'diagnostic export reminds users to review before sharing');
  check(await page.locator('#diagnosticsText').isVisible(),'bounded report is rendered inline for browsers without reliable downloads');
  check(await page.locator('#diagnosticsText').textContent().then(t=>t.includes('diagnostic report')),'inline report contains the bounded text');
  await page.unroute('**/api/diagnostics');
  await page.route('**/api/diagnostics',route=>route.fulfill({status:500,body:'Unavailable'}));
  await page.locator('#diagnosticsDownload').click();
  await page.waitForFunction(()=>document.querySelector('#diagnosticsStatus').textContent.includes('failed'));
  check(await page.locator('#diagnosticsStatus').textContent().then(t=>t.includes('failed')),'failed diagnostic generation reports failure');
  check(await page.locator('#diagnosticsDownload').isEnabled(),'failed download permits retry');
  await page.unroute('**/api/diagnostics');
  await page.route('**/api/diagnostics',route=>route.fulfill({status:200,body:'x'.repeat(24577)}));
  await page.locator('#diagnosticsDownload').click();
  await page.waitForFunction(()=>document.querySelector('#diagnosticsStatus').textContent.includes('failed'));
  check(await page.locator('#diagnosticsStatus').textContent().then(t=>t.includes('failed')),'oversized diagnostic report is rejected');
  await page.unroute('**/api/diagnostics');
  await page.evaluate(()=>switchTab('remap'));
  // Mutation endpoints: exact query contract, optimistic rollback and errors.
  await page.evaluate(()=>{switchTab('help');goSec('pause',true)});
  let pauseQuery='';
  await page.route('**/api/pause?*',async route=>{pauseQuery=route.request().url();await route.fulfill({status:200,body:'paused'})});
  await page.locator('#pauseBtn').click();
  await page.waitForFunction(()=>document.querySelector('#toast').textContent==='Paused');
  check(pauseQuery.includes('/api/pause?on=1'),'pause mutation uses on=1');
  await page.unroute('**/api/pause?*');

  let hooksQueries=[],hooksInput=1;
  await page.route('**/api/gamehooks*',async route=>{
    if(route.request().method()==='POST'){hooksQueries.push(route.request().url());hooksInput=0}
    await route.fulfill({status:200,contentType:'application/json',body:JSON.stringify({input:hooksInput,vibration:1,audio:0,mode:2,policy:1,title:'PPSA00001',state:2,owner:1,vcalls:1})});
  });
  await page.evaluate(async()=>{await paintHooks()});
  await page.locator('#ghIn').uncheck();
  await page.waitForFunction(()=>document.querySelector('#ghIn').checked===false);
  check(hooksQueries.some(u=>u.includes('input=0')),'hook switch sends the exact input key');
  await page.unroute('**/api/gamehooks*');

  await page.route('**/api/gamehooks*',r=>r.fulfill({json:{policy:0,saved:0,attached:0,feedback:1,input:0,vibration:1,audio:1,mode:2}}));
  await page.locator('#ghRec').click();
  await page.waitForFunction(()=>$('#toast').textContent.includes('Preferences saved'));
  check(await page.evaluate(()=>!$('#ghOn').checked&&$('#ghStatus').textContent.includes('Classic')),'Quick setup keeps disabled hooks off and reports the separate classic route');
  await page.unroute('**/api/gamehooks*');

  let handoffQuery='',handoffAllowed=false;
  await page.route('**/api/dualsense*',async route=>{
    if(route.request().method()==='POST'){handoffQuery=route.request().url();handoffAllowed=true}
    await route.fulfill({status:200,contentType:'application/json',body:JSON.stringify({allowed:handoffAllowed,enabled:false,state:'idle',pads:1,ret:0})});
  });
  await page.evaluate(()=>{paintDs()});
  await page.evaluate(()=>{window.confirm=()=>true});
  await page.locator('#dsEnable').check();
  await page.waitForFunction(()=>document.querySelector('#dsEnable').checked===true);
  check(handoffQuery.includes('handoff=1'),'hand-off switch persists the policy flag');
  await page.unroute('**/api/dualsense*');

  let bridgeQuery='',bridgeEnabled=false;
  await page.route('**/api/bridge*',async route=>{
    if(route.request().method()==='POST'){bridgeQuery=route.request().url();bridgeEnabled=true}
    await route.fulfill({status:200,contentType:'application/json',body:JSON.stringify({enabled:bridgeEnabled,active:bridgeEnabled,title:'PPSA00001',state:3,result:2,scan:0})});
  });
  await page.evaluate(()=>{paintBridge()});
  await page.locator('#bridgeEnable').check();
  await page.waitForFunction(()=>document.querySelector('#bridgeEnable').checked===true);
  check(bridgeQuery.includes('enable=1'),'bridge switch persists the policy flag');
  await page.unroute('**/api/bridge*');

  await page.route('**/api/log*',route=>route.fulfill({status:200,contentType:'text/plain',body:'filtered log line\n'}));
  await page.locator('#logShow').click();
  await page.waitForFunction(()=>!document.querySelector('#log').hidden);
  check((await page.locator('#log').textContent()).includes('filtered log line'),'log viewer renders the sanitized tail');
  await page.unroute('**/api/log*');

  // The status request started before a rename must not roll either label back.
  {
    const client=await page.context().newPage(),id='PPSA00211',root='http://127.0.0.1:8765/';
    const url=root+'api/profile?id='+id;
    const state={active:id,title:id,active_name:'Old Name',override:id};
    let hold=false,resume,started;
    const gate=new Promise(r=>resume=r),waiting=new Promise(r=>started=r);
    try{
      await client.request.post(url,{data:'name=Old Name\n'});
      await client.route('**/api/status',async route=>{
        const json={...state};
        if(hold){started();await gate}
        await route.fulfill({json});
      });
      await client.goto(root+'#remap/profile='+id+'/buttons');
      await client.waitForFunction(()=>!!saved&&!!pollTimer&&editing==='PPSA00211');
      hold=true;await waiting;
      await client.evaluate(async()=>{window.prompt=()=>'Racing';await $('#rename').onclick()});
      check(await client.evaluate(()=>$('#prof').selectedOptions[0].textContent.startsWith('Racing')&&
        $('#mode').selectedOptions[0].textContent==='Always Racing'),
        'confirmed rename updates both labels before any fresh poll');
      state.active_name='Racing';hold=false;resume();
      await client.waitForFunction(()=>$('#nowBadge').textContent==='Locked: Racing'&&!polling);
      const revision=await client.evaluate(()=>{setSl('DEADZONE',27);return editorRevision});
      const renamed=await client.request.post(url,{headers:{'X-Profile-Revision':revision},data:'name=Touring\n'});
      state.active_name='Touring';state.override='';
      await client.waitForFunction(()=>$('#nowBadge').textContent.includes('Touring'));
      check(renamed.ok()&&await client.evaluate(()=>$('#mode').value===''&&
        $('#mode option[value=PPSA00211]').textContent==='Always Touring'&&
        $('#prof').selectedOptions[0].textContent.startsWith('Touring')&&isDirty()&&
        cur.DEADZONE==='27'&&cur.name==='Racing'),
        'automatic mode reflects an external rename in both selectors without changing the open draft');
      await client.request.post(root+'api/delete?id='+id,{headers:{'X-Profile-Revision':renamed.headers()['x-profile-revision']}});
    }finally{resume();await client.close()}
  }
  let overrideQuery='',applied={active:'default',active_name:'Default',override:'default'};
  await page.route('**/api/status',r=>r.fulfill({json:applied}));
  await page.route('**/api/override*',async route=>{overrideQuery=route.request().url();await route.fulfill({status:200,body:'ok'})});
  await page.evaluate(()=>{switchTab('remap')});
  await page.selectOption('#mode','default');
  await page.waitForFunction(()=>document.querySelector('#toast').textContent.includes('Locked'));
  check(overrideQuery.includes('/api/override?id=default'),'per-game profile lock uses the selected id');
  applied={active:'default',active_name:'Default',override:'PPSA00001',lock_fallback:1};
  await page.waitForFunction(()=>!$('#mode').disabled);
  await page.selectOption('#mode','PPSA00001');
  await page.waitForFunction(()=>!$('#mode').disabled&&$('#nowBadge').textContent.includes('unavailable'));
  check(await page.evaluate(()=>!$('#toast').textContent.startsWith('Locked to')&&$('#toast').textContent.includes('Default')),
    'HTTP success cannot confirm a lock when fallback is active');
  applied={active:'PPSA00001',active_name:'Renamed',override:'PPSA00001'};
  await page.waitForFunction(()=>$('#nowBadge').textContent==='Locked: Renamed');
  check(await page.evaluate(()=>$('#mode').selectedOptions[0].textContent==='Always Renamed'),
    'active name replaces the old label even for an existing library ID');
  applied={active:'PPSA44444',active_name:'Racing',override:'PPSA44444'};
  await page.waitForFunction(()=>$('#nowBadge').textContent==='Locked: Racing');
  check(await page.evaluate(()=>$('#mode').selectedOptions[0].textContent.includes('Racing')&&
    !$('#mode').selectedOptions[0].textContent.includes('Unavailable')),'fresh active status wins over a stale list');
  await page.unroute('**/api/status');await page.unroute('**/api/override*');
  // Follow-up audit. Use real profile requests and control only response order.
  const duplicate = id=>page.evaluate(id=>{
    const names=[id,'Duplicate fixture'];window.prompt=()=>names.shift();
    return $('#dup').onclick();
  },id);
  await page.evaluate(()=>load('default',true));
  for(const lost of [false,true]){
    const id=lost?'raceLost':'raceNormal';
    check(await page.evaluate(async({lost,id})=>{
      const original=window.fetch,names=[id,'Copy'],url='/api/profile?id='+id;
      let created=false,changed=false;
      window.prompt=()=>names.shift();
      window.fetch=async(path,opt={})=>{
        if(path===url&&opt.method==='POST'){
          const response=await original(path,opt);created=response.ok;
          if(lost)throw new DOMException('timeout','AbortError');
          return response;
        }
        if(created&&!changed&&path.startsWith('/api/profiles?')){
          const rev=(await original(url)).headers.get('X-Profile-Revision');
          changed=(await original(url,{method:'POST',headers:{'X-Profile-Revision':rev},body:'DEADZONE=16\n'})).ok;
        }
        return original(path,opt);
      };
      setSl('DEADZONE',31);await $('#dup').onclick();window.fetch=original;
      return changed&&editing==='default'&&cur.DEADZONE==='31'&&isDirty()&&$('#toast').textContent.includes('changed');
    },{lost,id}),'copy replacement retains the original draft, lost reply '+lost);
    await page.evaluate(()=>load('default',true));
  }
  const pendingCopy=await gateProfile('lateCopy','POST');
  const copyResult=duplicate('lateCopy');
  await pendingCopy.started;
  await page.evaluate(()=>{cur.DEADZONE='27';render()});
  pendingCopy.release();await copyResult;await pendingCopy.remove();
  check(await page.evaluate(()=>editing==='default'&&cur.DEADZONE==='27'&&isDirty()),'late duplication cannot discard newer edits');
  await page.evaluate(()=>load('default',true));
  const failedList=r=>r.fulfill({status:503,body:'Unavailable'});
  await page.route('**/api/profiles*',failedList);
  await duplicate('listCopy');
  check(await page.evaluate(()=>editing==='listCopy'&&$('#prof').value===editing&&!$('#listError').hidden),'copy remains selectable while list refresh is down');
  await page.unroute('**/api/profiles*',failedList);
  await page.evaluate(()=>refreshList());
  const peer=await page.context().newPage();
  await peer.goto('http://127.0.0.1:8765/#remap/profile=listCopy/buttons');
  await peer.waitForFunction(()=>editing==='listCopy'&&saved!=='');
  check(await peer.evaluate(()=>{cur.DEADZONE='31';render();return saveCurrent()}),'second editor updates the revision');
  await page.evaluate(()=>{window.confirm=()=>true;return $('#del').onclick()});
  check(await page.evaluate(()=>editing==='listCopy'&&!$('#conflict').hidden),'stale delete offers recovery and keeps the editor');
  await peer.close();
  await page.evaluate(()=>load('listCopy',true));
  check(await page.evaluate(()=>cur.DEADZONE==='31'),'stale delete did not remove the other edit');
  await page.evaluate(()=>$('#del').onclick());
  check(await page.evaluate(()=>editing==='default'&&![...$('#prof').options].some(o=>o.value==='listCopy')),'successful delete removes temporary selector option');
  let statusDown=false;
  await page.route('**/api/status',r=>statusDown?r.fulfill({status:503,body:'offline'}):r.fulfill({json:{paused:1,active:'default',connected:1}}));
  await page.waitForFunction(()=>$('#pauseBtn').textContent==='Resume now');
  statusDown=true;
  await page.waitForFunction(()=>$('#conn').textContent==='Backend offline');
  check(await page.locator('#pauseBtn').isDisabled(),'offline Resume cannot send the opposite command');
  statusDown=false;
  await page.waitForFunction(()=>!$('#pauseBtn').disabled&&$('#pauseBtn').textContent==='Resume now');
  let resumed='';
  await page.route('**/api/pause?*',r=>{resumed=r.request().url();return r.fulfill({body:'resumed'})});
  await page.evaluate(()=>$('#pauseBtn').onclick());
  check(resumed.endsWith('on=0'),'fresh status re-enables Resume with the right command');
  await page.unroute('**/api/pause?*');await page.unroute('**/api/status');
  let slowGets=0,resolveSlow;
  const slow=new Promise(resolve=>resolveSlow=resolve);
  await page.route('**/api/gamehooks',async r=>{
    slowGets++;await slow;
    await r.fulfill({json:{saved:1,policy:1,input:1,vibration:1,audio:0,mode:2,attached:0,feedback:1}});
  });
  await page.evaluate(()=>{switchTab('help');window.slowStatus=paintHooks()});
  await page.waitForTimeout(1250);
  resolveSlow();await page.evaluate(()=>window.slowStatus);
  check(slowGets===1&&await page.evaluate(()=>$('#ghOn').checked&&$('#ghStatus').textContent.includes('Classic')),'slow service GET is shared across polls and still paints');
  await page.unroute('**/api/gamehooks');
  {
    async function cancelRename(tab){
      let writes=0;
      const count=req=>{if(req.method()==='POST'&&req.url().includes('/api/profile?'))writes++};
      tab.on('request',count);
      const intact=await tab.evaluate(async()=>{
        const before=fmt(cur),dirtyBefore=isDirty(),prompt=window.prompt,confirm=window.confirm;
        let asked=0;
        window.prompt=()=>'Cancelled name';window.confirm=()=>{asked++;return false};
        try{await $('#rename').onclick()}finally{window.prompt=prompt;window.confirm=confirm}
        return asked===1&&fmt(cur)===before&&isDirty()===dirtyBefore&&
          $('#savebar').classList.contains('show')===dirtyBefore;
      });
      tab.off('request',count);
      return intact&&!writes;
    }
    // An edit made after the delete request stays local until explicitly restored.
    await duplicate('restoreCopy');
    const heldDelete=await gateProfile('restoreCopy','DELETE');
    const deletingDraft=page.evaluate(()=>$('#del').onclick());
    await heldDelete.started;
    await page.evaluate(()=>{cur.DEADZONE='23';render()});
    heldDelete.release();await deletingDraft;await heldDelete.remove();
    check(await page.evaluate(async()=>{
      window.confirm=()=>false;
      return editing==='restoreCopy'&&$('#save').textContent==='Restore profile'&&
        $('#del').disabled&&!await saveCurrent()&&isDirty()&&cur.DEADZONE==='23';
    }),'declining restore leaves the newer local draft open');
    check(await cancelRename(page),'cancelling rename preserves all newer unsaved edits after deletion');
    check(await page.evaluate(async()=>{
      const original=window.fetch;let posts=0;
      window.confirm=()=>true;
      window.fetch=(path,opt={})=>{
        if(path.startsWith('/api/profile?')&&opt.method==='POST'){
          ++posts;throw new DOMException('timeout','AbortError');
        }
        return original(path,opt);
      };
      try{
        return !await saveCurrent()&&saveUnconfirmed&&!await saveCurrent(undefined,true)&&posts===1&&
          !saveUnconfirmed&&isDirty()&&cur.DEADZONE==='23'&&$('#save').textContent==='Restore profile';
      }finally{window.fetch=original}
    }),'checking an undelivered restore permits another explicit attempt without replay');
    check(await page.evaluate(async()=>{
      const original=window.fetch;let posts=0,confirms=0;
      window.confirm=()=>++confirms===1;
      window.fetch=async(path,opt={})=>{
        const res=await original(path,opt);
        if(path==='/api/profile?id=restoreCopy'&&opt.method==='POST'&&++posts===1){
          const removed=await original('/api/delete?id=restoreCopy',{method:'POST',
            headers:{'X-Profile-Revision':res.headers.get('X-Profile-Revision')}});
          if(!res.ok||!removed.ok)throw Error('restore/delete fixture failed');
        }
        return res;
      };
      try{
        return !await saveCurrent()&&saveUnconfirmed&&!await saveCurrent(undefined,true)&&
          !pendingSave&&editorRevision==='new'&&$('#save').textContent==='Restore profile'&&
          !await saveCurrent()&&confirms===2&&posts===1&&cur.DEADZONE==='23'&&isDirty();
      }finally{window.fetch=original;window.confirm=()=>true}
    }),'deletion after successful Restore returns to conditional creation with fresh consent');
    check(await page.evaluate(async()=>{
      const path='/api/profile?id=restoreCopy';
      const other=await fetchProfile(path,{method:'POST',headers:{'X-Profile-Revision':'new'},body:'DEADZONE=11\n'});
      const blocked=!await saveCurrent()&&isDirty()&&cur.DEADZONE==='23'&&!$('#conflict').hidden&&
        (await fetchProfile(path)).profile.DEADZONE==='11';
      await api('/api/delete?id=restoreCopy',{method:'POST',headers:{'X-Profile-Revision':other.revision}});
      return blocked;
    }),'explicit restore cannot overwrite a concurrently recreated profile');
    check(await page.evaluate(async()=>{
      const original=window.fetch;let posts=0;
      window.fetch=async(path,opt={})=>{
        const response=await original(path,opt);
        if(path.startsWith('/api/profile?')&&opt.method==='POST'&&++posts===1)
          throw new DOMException('lost reply','AbortError');
        return response;
      };
      try{
        return await saveCurrent()&&posts===1&&!isDirty()&&!$('#del').disabled&&
          (await fetchProfile('/api/profile?id=restoreCopy')).profile.DEADZONE==='23';
      }finally{window.fetch=original}
    }),'explicit restore confirms a lost reply by reading the new revision once');
    // Start without any cached list. A second 503 must keep the actual target.
    const cold=await page.context().newPage();
    cold.on('pageerror',error=>errors.push(error.message));
    await cold.route('**/api/profiles*',failedList);
    await cold.goto('http://127.0.0.1:8765/#remap/profile=default/buttons');
    await cold.waitForFunction(()=>saved!==''&&!$('#listError').hidden);
    await cold.evaluate(async()=>{
      const names=['freshCopy','Fresh copy'];window.prompt=()=>names.shift();
      await $('#dup').onclick();await $('#retryList').onclick();
    });
    const consistent=await cold.evaluate(()=>editing==='freshCopy'&&$('#prof').value===editing);
    const target=await cold.evaluate(async()=>{
      cur.DEADZONE='29';render();
      return await saveCurrent()&&$('#prof').value===editing&&
        (await fetchProfile('/api/profile?id=freshCopy')).profile.DEADZONE==='29';
    });
    await cold.unroute('**/api/profiles*',failedList);
    await cold.evaluate(()=>refreshList());
    const recovered=await cold.evaluate(()=>$('#prof').value===editing&&!$('#prof option[data-temporary]'));
    await cold.route('**/api/profile?id=default',failedList);
    await cold.evaluate(()=>{window.confirm=()=>true;return $('#del').onclick()});
    const deletedState=await cold.evaluate(()=>$('#del').disabled&&!$('#loadError').hidden&&
      $('#pstate').textContent.includes('Deleted')&&$('#toast').textContent!=='Deleted'&&!isDirty());
    check(await cancelRename(cold),'cancelled rename of clean deleted profile leaves no hidden change or write');
    await cold.unroute('**/api/profile?id=default',failedList);
    await cold.evaluate(()=>$('#retryLoad').onclick());
    const retryOk=await cold.evaluate(()=>editing==='default'&&$('#pstate').textContent==='Saved'&&
      ![...$('#prof').options].some(o=>o.value==='freshCopy'));
    // Keep the first response pending across tab changes and timer ticks.
    let attempts=0,releaseStuck;
    const stuck=new Promise(resolve=>releaseStuck=resolve);
    await cold.route('**/api/gamehooks',async route=>{
      const first=++attempts===1;
      if(first)await stuck;
      await route.fulfill({json:{saved:first?0:1,policy:first?0:1,mode:2,feedback:1}});
    });
    await cold.evaluate(()=>{switchTab('help');switchTab('remap');switchTab('help')});
    const resumedRead=await cold.waitForFunction(()=>$('#ghOn').checked,null,{timeout:11000}).then(()=>true,()=>false);
    releaseStuck();await cold.waitForTimeout(100);
    const freshRead=await cold.evaluate(()=>$('#ghOn').checked);
    await cold.close();
    check(consistent&&target&&recovered,'cold list failure, retry, save and recovery keep the selected ID');
    check(deletedState&&retryOk,'deleted profile is marked and cannot be deleted twice while Default is unavailable');
    check(resumedRead&&attempts>=2&&freshRead,'hung Game Hooks read expires and cannot overwrite its successor');
  }
  {
    // Scale only request deadlines. Simulate a stalled response body as well as a stalled fetch.
    const tab=await page.context().newPage();
    tab.on('pageerror',error=>errors.push(error.message));
    await tab.addInitScript(()=>{
      const timer=window.setTimeout,original=window.fetch;
      window.setTimeout=(fn,ms,...args)=>timer(fn,ms===8000?350:ms,...args);
      window.step='start';window.writes=0;window.reads=0;window.aborts=0;
      const stall=signal=>new Promise((resolve,reject)=>signal?.addEventListener('abort',()=>{
        window.aborts++;reject(new DOMException('timeout','AbortError'));
      },{once:true}));
      window.fetch=async(path,opt={})=>{
        if(path==='/api/status'){
          if(window.step==='start'){window.step='live';return stall(opt.signal)}
          if(window.step==='held')return {ok:true,status:200,text:()=>stall(opt.signal)};
          return Response.json({active:'default',connected:1,paused:+(window.step==='resume')});
        }
        if(String(path).startsWith('/api/gamehooks')){
          if(opt.method==='POST'){window.writes++;return stall(opt.signal)}
          window.reads++;
          if(window.step==='held')return new Response('offline',{status:503});
          return Response.json({saved:0,policy:0,mode:2,vibration:+!window.writes});
        }
        return original(path,opt);
      };
    });
    await tab.goto('http://127.0.0.1:8765/#remap/profile=default/buttons');
    await tab.waitForFunction(()=>saved!==''&&!$('#pauseBtn').disabled,null,{timeout:3500});
    check(await tab.evaluate(()=>window.aborts===1&&$('#conn').textContent==='Controller connected'),
      'startup status timeout still permits profile load and recovery');
    await tab.evaluate(async()=>{switchTab('help');await paintHooks()});
    const locked=await tab.evaluate(async()=>{
      window.step='held';window.confirm=()=>true;window.beforeReads=window.reads;
      $('#ghVib').click();$('#ghOn').click();$('#ghRec').click();
      return ['ghOn','ghIn','ghVib','ghAud','ghMode','ghRec'].every(id=>document.getElementById(id).disabled);
    });
    await tab.waitForFunction(()=>window.aborts===3&&window.reads>window.beforeReads&&status.offline,null,{timeout:3000});
    check(locked&&await tab.evaluate(()=>window.writes===1&&$('#ghOn').disabled&&
      $('#ghStatus').textContent.includes('not confirmed')),'one writer, unknown outcome and locked controls on failed readback');
    check(await tab.evaluate(()=>$('#pauseBtn').disabled&&$('#conn').textContent==='Backend offline'),
      'stalled status body disables stale Pause action');
    await tab.evaluate(()=>{window.step='resume'});
    await tab.waitForFunction(()=>!$('#ghOn').disabled&&!$('#pauseBtn').disabled,null,{timeout:3500});
    check(await tab.evaluate(()=>!$('#ghVib').checked&&!$('#ghOn').checked&&window.writes===1&&
      $('#pauseBtn').textContent==='Resume now'),'fresh reads reconcile saved state after timeout without replay');
    check(await tab.evaluate(()=>{
      status.hap={sent:1,fail:1,err:0,via:1,stop:-1};status.haptics=1;paintHap();
      const mixed=$('#hapDiag').textContent;
      status.haptics=0;paintHap();
      const disconnected=$('#hapDiag').textContent;
      status.hap.stop=1;paintHap();
      return mixed.includes('USB transfer completed')&&mixed.includes('not confirmed')&&
        disconnected.includes('not confirmed')&&$('#hapDiag').textContent.includes('all routes confirmed');
    }),'last USB result and aggregate stop remain distinct after disconnect');
    await tab.close();
  }
  check(errors.length===0, 'no JavaScript runtime errors');
  return {result:'PASS',checks:passed.length,passed,decoded,hardware:'NOT_RUN; loopback fixture only'};
}
