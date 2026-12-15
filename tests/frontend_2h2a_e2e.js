'use strict';

const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const {spawn} = require('child_process');

const BASE_URL = process.env.BASE_URL || 'http://localhost:8080';
const screenshotPath = path.resolve(process.env.FRONTEND_2H2A_SCREENSHOT || 'docs/evidence/ui-2h2a.png');
const browserPath = process.env.BROWSER_BIN || [
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Google/Chrome/Application/chrome.exe',
].find(fs.existsSync);
if (!browserPath) throw new Error('No Edge/Chrome binary found; set BROWSER_BIN.');
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function stopBrowser(browser) { await new Promise((resolve) => { if (browser.exitCode !== null) return resolve(); const timer = setTimeout(resolve, 2000); browser.once('exit', () => { clearTimeout(timer); resolve(); }); try { browser.kill(); } catch { clearTimeout(timer); resolve(); } }); }
function removeProfile(profile) { try { fs.rmSync(profile, {recursive:true, force:true, maxRetries:10, retryDelay:200}); } catch (error) { console.error('warning: browser profile cleanup failed:', error.message); } }
class CDP {
  constructor(url) { this.url=url; this.id=0; this.pending=new Map(); this.events=[]; this.exceptions=[]; }
  async connect() {
    this.socket=new WebSocket(this.url);
    await new Promise((resolve,reject)=>{ this.socket.addEventListener('open',resolve,{once:true}); this.socket.addEventListener('error',reject,{once:true}); });
    this.socket.addEventListener('message',(event)=>{
      const message=JSON.parse(String(event.data));
      if(message.id&&this.pending.has(message.id)){ const pending=this.pending.get(message.id); this.pending.delete(message.id); if(message.error) pending.reject(new Error(message.error.message)); else pending.resolve(message.result); return; }
      this.events.push(message);
      if(message.method==='Runtime.exceptionThrown') this.exceptions.push(message.params.exceptionDetails?.text||'runtime exception');
    });
  }
  send(method,params={},sessionId){ const id=++this.id; const payload={id,method,params}; if(sessionId) payload.sessionId=sessionId; this.socket.send(JSON.stringify(payload)); return new Promise((resolve,reject)=>this.pending.set(id,{resolve,reject})); }
  close(){ this.socket?.close(); }
}

(async()=>{
  const launches=[];
  async function launch(label){
    const profile=fs.mkdtempSync(path.join(os.tmpdir(),`ai-workspace-2h2a-${label}-`));
    const browser=spawn(browserPath,['--headless=new','--remote-debugging-port=0','--remote-allow-origins=*',`--user-data-dir=${profile}`,'--no-first-run','--disable-gpu','--disable-background-timer-throttling','--disable-renderer-backgrounding','--disable-backgrounding-occluded-windows','--window-size=1360,980','about:blank'],{stdio:'ignore'});
    const item={label,profile,browser,cdp:null}; launches.push(item);
    const portFile=path.join(profile,'DevToolsActivePort');
    for(let i=0;i<200&&!fs.existsSync(portFile);i+=1) await sleep(100);
    if(!fs.existsSync(portFile)) throw new Error(`${label}: browser DevTools port did not become ready`);
    const [port,wsPath]=fs.readFileSync(portFile,'utf8').trim().split(/\r?\n/);
    item.cdp=new CDP(`ws://127.0.0.1:${port}${wsPath}`); await item.cdp.connect();
    return item;
  }
  async function openPage(browser,label){
    const cdp=browser.cdp;
    const context=await cdp.send('Target.createBrowserContext');
    const target=await cdp.send('Target.createTarget',{url:'about:blank',browserContextId:context.browserContextId});
    const attached=await cdp.send('Target.attachToTarget',{targetId:target.targetId,flatten:true});
    const session=attached.sessionId;
    await cdp.send('Page.enable',{},session); await cdp.send('Runtime.enable',{},session); await cdp.send('Network.enable',{},session);
    await cdp.send('Emulation.setDeviceMetricsOverride',{width:1360,height:980,deviceScaleFactor:1,mobile:false},session);
    await cdp.send('Page.bringToFront',{},session);
    const evaluate=async(expression)=>{ const result=await cdp.send('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true},session); if(result.exceptionDetails) throw new Error(result.exceptionDetails.text||`${label}: page evaluation failed`); return result.result.value; };
    const waitFor=async(expression,timeout=25000,labelText=expression)=>{
      const deadline=Date.now()+timeout;
      while(Date.now()<deadline){ try{ if(await evaluate(expression)) return; }catch{} await sleep(150); }
      let debug={};
      try{ debug=JSON.parse(await evaluate(`JSON.stringify({hidden:document.hidden,project:document.getElementById('project-name')?.textContent,conversation:document.getElementById('conversation-title')?.textContent,runState:document.getElementById('run-state-text')?.textContent,domMessages:Array.from(document.querySelectorAll('.message .message-content')).map((node)=>node.textContent).slice(-10),body:document.body.innerText.slice(0,1000)})`)); }
      catch(error){ debug.pageDebugError=String(error); }
      debug.messagePolls=cdp.events.filter((event)=>event.method==='Network.requestWillBeSent'&&String(event.params?.request?.url||'').includes('/messages')).length;
      const messageResponses=cdp.events.filter((event)=>event.method==='Network.responseReceived'&&String(event.params?.response?.url||'').includes('/messages'));
      debug.messageResponses=messageResponses.length;
      debug.messageStatuses=messageResponses.map((event)=>event.params.response.status).join(',');
      debug.lastMessageBodies=[];
      for(const event of messageResponses.slice(-2)){ try{ const body=await cdp.send('Network.getResponseBody',{requestId:event.params.requestId},session); debug.lastMessageBodies.push(String(body.body).slice(0,1500)); }catch(error){ debug.lastMessageBodies.push(String(error)); } }
      throw new Error(`${label}: timed out waiting for ${labelText}: ${JSON.stringify(debug)}`);
    };
    await cdp.send('Page.navigate',{url:`${BASE_URL}/`},session);
    await waitFor("document.readyState === 'complete'",20000,'page load');
    return {label,cdp,session,evaluate,waitFor};
  }
  try{
    async function login(page,username){
      await page.evaluate(`(()=>{ document.getElementById('username').value='${username}'; document.getElementById('password').value='demo1234'; document.getElementById('login-form').requestSubmit(); return true; })()`);
      await page.waitFor("!document.getElementById('workspace-view').classList.contains('hidden')",20000,`${page.label} login`);
    }
    async function api(page,method,url,body){
      const literal=JSON.stringify({method,url,body:body??null});
      return page.evaluate(`(async()=>{ const input=${literal}; const headers={'X-Request-ID':'browser-'+crypto.randomUUID()}; if(input.body!==null) headers['Content-Type']='application/json'; const response=await fetch(input.url,{method:input.method,headers,credentials:'same-origin',body:input.body===null?undefined:JSON.stringify(input.body)}); const text=await response.text(); if(!response.ok) throw new Error(response.status+':'+text); return text?JSON.parse(text):null; })()`);
    }
    async function selectProject(page,projectId){
      await page.evaluate(`localStorage.setItem('workspace.projectId','${projectId}'); location.reload(); true`);
      await page.waitFor("document.readyState === 'complete'",20000,`${page.label} reload`);
      await page.waitFor("!document.getElementById('workspace-view').classList.contains('hidden')",20000,`${page.label} workspace reload`);
      await page.waitFor("document.getElementById('project-name').textContent !== '未选择 Project'",25000,`${page.label} project load`);
    }
    async function setAgent(page,agentId){ await page.evaluate(`(()=>{ const select=document.getElementById('agent-select'); select.value='${agentId}'; select.dispatchEvent(new Event('change',{bubbles:true})); return select.value; })()`); await page.waitFor(`document.getElementById('agent-select').value === '${agentId}'`,10000,`${page.label} target Agent`); }
    async function sendInUi(page,prompt){ await page.evaluate(`(()=>{ const input=document.getElementById('message-input'); input.value=${JSON.stringify(prompt)}; input.setSelectionRange(input.value.length,input.value.length); document.getElementById('mention-agent-button').click(); document.getElementById('message-form').requestSubmit(); return true; })()`); }

    const ownerPage=await openPage(await launch('owner'),'owner');
    const editorPage=await openPage(await launch('editor'),'editor');
    await login(ownerPage,'demo'); await login(editorPage,'other');
    const editorUser=await api(editorPage,'GET','/api/v1/me');
    const unique=Date.now().toString(36);
    const project=await api(ownerPage,'POST','/api/v1/projects',{name:`2H2A UI ${unique}`,description:'Two humans, two Agents browser acceptance',intake:{goal:'Shared demo'}});
    await api(ownerPage,'POST',`/api/v1/projects/${project.id}/members`,{user_id:editorUser.id,role:'editor'});
    const ownerAgent=await api(ownerPage,'POST','/api/v1/agents',{name:`Owner UI Agent ${unique}`,system_prompt:'Reply as Owner UI Agent.'});
    await api(ownerPage,'POST',`/api/v1/projects/${project.id}/agents`,{agent_id:ownerAgent.id});
    const editorAgent=await api(editorPage,'POST','/api/v1/agents',{name:`Editor UI Agent ${unique}`,system_prompt:'Reply as Editor UI Agent.'});
    await api(editorPage,'POST',`/api/v1/projects/${project.id}/agents`,{agent_id:editorAgent.id});
    const conversation=await api(ownerPage,'POST',`/api/v1/projects/${project.id}/conversations`,{agent_id:ownerAgent.id,title:`Shared UI Conversation ${unique}`});

    await selectProject(ownerPage,project.id); await selectProject(editorPage,project.id);
    await ownerPage.waitFor(`document.getElementById('conversation-title').textContent === '${conversation.title}'`,25000,'owner shared conversation');
    await editorPage.waitFor(`document.getElementById('conversation-title').textContent === '${conversation.title}'`,25000,'editor shared conversation');
    async function checkIntake(page, editable) {
      const access = await page.evaluate(`(() => {
        document.getElementById('project-settings').click();
        document.getElementById('project-intake').open = true;
        const goal = document.querySelector('#intake-form [name=goal]');
        const canSave = document.getElementById('save-intake').getClientRects().length > 0;
        document.getElementById('project-settings-dialog').close();
        return [goal.value, !goal.readOnly, canSave];
      })()`);
      assert.deepStrictEqual(access, ['Shared demo', editable, editable]);
    }
    await checkIntake(ownerPage, true);
    await checkIntake(editorPage, false);
    const ownerAccessUi=await ownerPage.evaluate(`(()=>({auditHidden:document.getElementById('audit-section').classList.contains('hidden'),archiveHidden:document.getElementById('archive-project').hidden}))()`);
    const editorAccessUi=await editorPage.evaluate(`(()=>({auditHidden:document.getElementById('audit-section').classList.contains('hidden'),archiveHidden:document.getElementById('archive-project').hidden}))()`);
    assert.strictEqual(ownerAccessUi.auditHidden,false,'owner must see audit entry'); assert.strictEqual(ownerAccessUi.archiveHidden,false,'owner must see archive entry');
    assert.strictEqual(editorAccessUi.auditHidden,true,'editor must not see audit entry'); assert.strictEqual(editorAccessUi.archiveHidden,true,'editor must not see archive entry');
    const conversationEventUrls=(page)=>page.cdp.events.filter((event)=>event.sessionId===page.session&&event.method==='Network.responseReceived'&&String(event.params?.response?.url||'').includes(`/api/v1/conversations/${conversation.id}/events`)).map((event)=>event.params.response.url);
    for(let i=0;i<40&&(!conversationEventUrls(ownerPage).length||!conversationEventUrls(editorPage).length);i+=1) await sleep(100);
    assert.ok(conversationEventUrls(ownerPage).length>0,'owner must subscribe to Conversation run.available SSE');
    assert.ok(conversationEventUrls(editorPage).length>0,'editor must subscribe to Conversation run.available SSE');

    await setAgent(ownerPage,ownerAgent.id);
    await ownerPage.waitFor("!document.getElementById('message-input').disabled && !document.getElementById('send-button').disabled",30000,'owner composer ready');
    const ownerPrompt=`owner-to-agent-${unique}`;
    await sendInUi(ownerPage,ownerPrompt);
    await ownerPage.waitFor(`Array.from(document.querySelectorAll('.message.user .message-content')).some((node)=>node.textContent.includes('${ownerPrompt}'))`,30000,'owner sent own message');
    await ownerPage.waitFor("document.getElementById('run-state-text').textContent === '已完成'",30000,'owner run complete');
    await editorPage.waitFor(`Array.from(document.querySelectorAll('.message.user .message-content')).some((node)=>node.textContent.includes('${ownerPrompt}'))`,30000,'editor sees owner message');
    await editorPage.waitFor(`Array.from(document.querySelectorAll('.message.agent .message-content')).some((node)=>node.textContent.includes('${ownerPrompt}'))`,30000,'editor sees owner Agent reply');
    await editorPage.waitFor(`Array.from(document.querySelectorAll('.message.agent .message-meta strong')).some((node)=>node.textContent.includes('${ownerAgent.name}'))`,30000,'owner Agent identity');
    const editorSseUrls=editorPage.cdp.events.filter((event)=>event.sessionId===editorPage.session&&event.method==='Network.responseReceived'&&String(event.params?.response?.url||'').includes(`/api/v1/runs/`)&&String(event.params?.response?.url||'').includes('/events')).map((event)=>event.params.response.url);
    assert.ok(editorSseUrls.length>0,'editor must subscribe to the shared Run SSE');

    await setAgent(editorPage,editorAgent.id);
    await editorPage.waitFor("!document.getElementById('message-input').disabled && !document.getElementById('send-button').disabled",30000,'editor composer ready');
    const editorPrompt=`editor-to-agent-${unique}`;
    await sendInUi(editorPage,editorPrompt);
    await editorPage.waitFor(`Array.from(document.querySelectorAll('.message.user .message-content')).some((node)=>node.textContent.includes('${editorPrompt}'))`,30000,'editor sent own message');
    await editorPage.waitFor("document.getElementById('run-state-text').textContent === '已完成'",30000,'editor run complete');
    await ownerPage.waitFor(`Array.from(document.querySelectorAll('.message.user .message-content')).some((node)=>node.textContent.includes('${editorPrompt}'))`,30000,'owner sees editor message');
    await ownerPage.waitFor(`Array.from(document.querySelectorAll('.message.agent .message-content')).some((node)=>node.textContent.includes('${editorPrompt}'))`,30000,'owner sees editor Agent reply');
    await ownerPage.waitFor(`Array.from(document.querySelectorAll('.message.agent .message-meta strong')).some((node)=>node.textContent.includes('${editorAgent.name}'))`,30000,'editor Agent identity');
    const ownerSseUrls=ownerPage.cdp.events.filter((event)=>event.sessionId===ownerPage.session&&event.method==='Network.responseReceived'&&String(event.params?.response?.url||'').includes(`/api/v1/runs/`)&&String(event.params?.response?.url||'').includes('/events')).map((event)=>event.params.response.url);
    const sharedMessages=(await api(ownerPage,'GET',`/api/v1/conversations/${conversation.id}/messages`)).items;
    const ownerChat = `${ownerPrompt} @${ownerAgent.name}`;
    const editorChat = `${editorPrompt} @${editorAgent.name}`;
    const ownerRunId=sharedMessages.find((message)=>message.content===ownerChat)?.run_id;
    const editorRunId=sharedMessages.find((message)=>message.content===editorChat)?.run_id;
    assert.ok(ownerRunId&&editorRunId&&editorSseUrls.some((url)=>url.includes(ownerRunId)),'editor must subscribe to owner Run SSE');
    assert.ok(ownerRunId&&editorRunId&&ownerSseUrls.some((url)=>url.includes(editorRunId)),'owner must subscribe to editor Run SSE');

    const ownerResult=await ownerPage.evaluate(`(()=>({messages:Array.from(document.querySelectorAll('.message .message-content')).map((node)=>node.textContent),agents:Array.from(document.querySelectorAll('.message.agent .message-meta strong')).map((node)=>node.textContent),role:document.getElementById('role-badge').textContent}))()`);
    const editorResult=await editorPage.evaluate(`(()=>({messages:Array.from(document.querySelectorAll('.message .message-content')).map((node)=>node.textContent),agents:Array.from(document.querySelectorAll('.message.agent .message-meta strong')).map((node)=>node.textContent),role:document.getElementById('role-badge').textContent}))()`);
    assert.strictEqual(ownerResult.role,'owner'); assert.strictEqual(editorResult.role,'editor');
    assert.ok(ownerResult.messages.includes(ownerChat)&&ownerResult.messages.includes(editorChat),JSON.stringify(ownerResult));
    assert.ok(editorResult.messages.includes(ownerChat)&&editorResult.messages.includes(editorChat),JSON.stringify(editorResult));
    assert.ok(ownerResult.agents.includes(ownerAgent.name)&&ownerResult.agents.includes(editorAgent.name),JSON.stringify(ownerResult));
    assert.ok(editorResult.agents.includes(ownerAgent.name)&&editorResult.agents.includes(editorAgent.name),JSON.stringify(editorResult));

    const dialogReady = "document.getElementById('room-workspace-dialog').open && document.getElementById('room-workspace-content').getAttribute('aria-busy') === 'false' && !document.getElementById('room-workspace-content').inert";
    const closeRoomDialog = "document.getElementById('room-workspace-dialog').close(); true";
    async function clickRoomAction(page, label) {
      const button = `Array.from(document.querySelectorAll('#room-workspace-content button')).find((node)=>node.textContent===${JSON.stringify(label)})`;
      await page.waitFor(`${dialogReady} && Boolean(${button})`, 10000, label);
      await page.evaluate(`${button}.click(); true`);
    }
    await ownerPage.evaluate(`document.getElementById('room-visibility').value='invited'; document.getElementById('new-conversation').click(); true`);
    await ownerPage.waitFor("document.getElementById('conversation-title').textContent.startsWith('受邀房间')", 15000, 'private room created');
    await ownerPage.evaluate("document.getElementById('open-room-workspace').click(); true");
    await clickRoomAction(ownerPage, '发送邀请');
    await ownerPage.waitFor(`${dialogReady} && document.getElementById('room-workspace-content').textContent.includes('待接受')`, 10000, 'room invitation sent');
    await editorPage.evaluate("document.getElementById('room-project-tools').click(); true");
    await clickRoomAction(editorPage, '接受邀请');
    const privateRoomButton = "Array.from(document.querySelectorAll('#conversation-list button')).find((node)=>node.textContent.startsWith('受邀房间'))";
    await editorPage.waitFor(`${dialogReady} && Boolean(${privateRoomButton})`, 10000, 'invited room appears');
    await editorPage.evaluate(closeRoomDialog);
    await editorPage.evaluate(`${privateRoomButton}.click(); document.getElementById('open-room-workspace').click(); true`);
    const documentBox = "document.querySelector('#room-workspace-content textarea')";
    await editorPage.waitFor(`${dialogReady} && Boolean(${documentBox})`, 10000, 'room document');
    await editorPage.evaluate(`${documentBox}.value='Workspace browser review'; true`);
    await clickRoomAction(editorPage, '提交变更审阅');
    await editorPage.waitFor(`${dialogReady} && document.getElementById('room-workspace-content').textContent.includes('待审阅')`, 10000, 'proposal submitted');
    await ownerPage.evaluate(closeRoomDialog);
    await ownerPage.evaluate("document.getElementById('open-room-workspace').click(); true");
    await clickRoomAction(ownerPage, '接受');
    await ownerPage.waitFor(`${dialogReady} && ${documentBox}?.value === 'Workspace browser review'`, 10000, 'proposal accepted');
    await ownerPage.evaluate(closeRoomDialog);
    await editorPage.evaluate(closeRoomDialog);

    const statsPath = `/api/v1/projects/${project.id}/room-plugins/doc-stats`;
    await api(ownerPage, 'POST', statsPath, {action:'install'});
    await api(ownerPage, 'POST', statsPath, {action:'enable'});
    await ownerPage.evaluate("document.getElementById('open-room-workspace').click(); true");
    await ownerPage.waitFor(`${dialogReady} && Boolean(document.querySelector('[aria-label="文档统计授权对象"]'))`, 10000, 'member grant picker');
    await ownerPage.evaluate(`document.querySelector('[aria-label="文档统计授权对象"]').value='${editorUser.id}'; true`);
    await clickRoomAction(ownerPage, '授权成员');
    await ownerPage.waitFor(`${dialogReady} && document.getElementById('room-workspace-content').textContent.includes('撤销文档统计授权')`, 10000, 'editor granted');
    assert.strictEqual(await ownerPage.evaluate("document.getElementById('room-workspace-content').textContent.includes('统计已保存的文档')"), false);
    await editorPage.evaluate("document.getElementById('open-room-workspace').click(); true");
    await clickRoomAction(editorPage, '统计已保存的文档');
    await editorPage.waitFor("document.getElementById('room-workspace-content').textContent.includes('24 字符 · 1 行')", 10000, 'editor invoked document statistics');
    await ownerPage.evaluate(closeRoomDialog);
    await editorPage.evaluate(closeRoomDialog);

    await api(ownerPage,'PATCH',`/api/v1/projects/${project.id}/members/${editorUser.id}`,{role:'viewer'});
    await editorPage.evaluate('location.reload(); true');
    await editorPage.waitFor("document.readyState === 'complete'",20000,'viewer reload');
    await editorPage.waitFor("document.getElementById('role-badge').textContent === 'viewer'",25000,'viewer role');
    await editorPage.waitFor("document.getElementById('message-input').disabled && document.getElementById('new-conversation').disabled && !document.getElementById('readonly-note').classList.contains('hidden')",20000,'viewer readonly UI');
    await checkIntake(editorPage, false);
    const viewerControls=await editorPage.evaluate(`(()=>({inputDisabled:document.getElementById('message-input').disabled,sendDisabled:document.getElementById('send-button').disabled,conversationDisabled:document.getElementById('new-conversation').disabled,retryHidden:document.getElementById('retry-button').classList.contains('hidden'),auditHidden:document.getElementById('audit-section').classList.contains('hidden'),archiveHidden:document.getElementById('archive-project').hidden}))()`);
    assert.strictEqual(viewerControls.inputDisabled,true); assert.strictEqual(viewerControls.sendDisabled,true); assert.strictEqual(viewerControls.conversationDisabled,true); assert.strictEqual(viewerControls.retryHidden,true); assert.strictEqual(viewerControls.auditHidden,true); assert.strictEqual(viewerControls.archiveHidden,true);
    const exceptions=[...ownerPage.cdp.exceptions,...editorPage.cdp.exceptions];
    if(exceptions.length) throw new Error(`Browser runtime exceptions: ${exceptions.join('; ')}`);

    fs.mkdirSync(path.dirname(screenshotPath),{recursive:true});
    const screenshot=await editorPage.cdp.send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false},editorPage.session);
    fs.writeFileSync(screenshotPath,Buffer.from(screenshot.data,'base64'));
    console.log(JSON.stringify({status:'PASS',project_id:project.id,conversation_id:conversation.id,owner_agent:ownerAgent.name,editor_agent:editorAgent.name,owner_sees_shared_history:true,editor_sees_shared_history:true,owner_conversation_sse:conversationEventUrls(ownerPage).length>0,editor_conversation_sse:conversationEventUrls(editorPage).length>0,owner_sse:ownerSseUrls.length>0,editor_sse:editorSseUrls.length>0,viewer_ui_readonly:true,owner_audit_archive_ui:true,viewer_hidden_sensitive_ui:true,screenshot:screenshotPath}));
  } finally {
    for(const item of launches) try{item.cdp?.close();}catch{}
    await Promise.all(launches.map((item)=>stopBrowser(item.browser)));
    for(const item of launches) removeProfile(item.profile);
  }
})().catch((error)=>{console.error(error.stack||error);process.exitCode=1;});
