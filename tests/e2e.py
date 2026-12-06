from __future__ import annotations
import http.cookiejar, json, os, subprocess, sys, time, urllib.error, urllib.parse, urllib.request, uuid
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
BASE=os.environ.get('BASE_URL','http://127.0.0.1:8080')
HELPER=Path(os.environ.get('DUPLICATE_HELPER','build/duplicate-callback.exe')).resolve()
TERMINAL={'message.completed','run.failed','run.cancelled'}
class ApiFailure(RuntimeError):
    def __init__(self,status,payload): super().__init__(f'HTTP {status}: {payload}');self.status=status;self.code=payload.get('code')
class Client:
    def __init__(self):
        self.cookies=http.cookiejar.CookieJar();self.opener=urllib.request.build_opener(urllib.request.HTTPCookieProcessor(self.cookies))
    def request(self,method,path,body=None,headers=None,request_id=None):
        rid=request_id or f'e2e-{uuid.uuid4()}';data=None if body is None else json.dumps(body,ensure_ascii=False).encode();req=urllib.request.Request(BASE+path,data=data,method=method);req.add_header('X-Request-ID',rid);req.add_header('Accept','application/json')
        if data is not None: req.add_header('Content-Type','application/json')
        for key,value in (headers or {}).items(): req.add_header(key,value)
        try:
            with self.opener.open(req,timeout=20) as response:
                if response.status==204:return None
                return json.loads(response.read().decode())
        except urllib.error.HTTPError as error:
            payload=json.loads(error.read().decode() or '{}');raise ApiFailure(error.code,payload) from error
    def events(self,run_id,after=0):
        query=urllib.parse.urlencode({'request_id':f'e2e-sse-{uuid.uuid4()}','after':after});req=urllib.request.Request(f'{BASE}/api/v1/runs/{run_id}/events?{query}');req.add_header('Accept','text/event-stream');req.add_header('X-Request-ID',f'e2e-sse-{uuid.uuid4()}');events=[];event_name='';event_data=''
        with self.opener.open(req,timeout=90) as response:
            while True:
                raw=response.readline()
                if not raw:break
                line=raw.decode().rstrip('\r\n')
                if line.startswith('event:'):event_name=line[6:].strip()
                elif line.startswith('data:'):event_data=line[5:].strip()
                elif line=='' and event_data:
                    envelope=json.loads(event_data)
                    if event_name and envelope.get('type')!=event_name:raise AssertionError('SSE event name does not match envelope type')
                    events.append(envelope)
                    if envelope['type'] in TERMINAL:break
                    event_name='';event_data=''
        return events
def login(client,username='demo',password='demo1234',origin=None):
    headers={}
    if origin: headers['Origin']=origin
    forwarded=os.environ.get('WORKSPACE_LOGIN_FORWARDED_FOR')
    if forwarded: headers['X-Forwarded-For']=forwarded
    headers=headers or None
    body = {'username': username, 'password': password}
    try:
        result = client.request('POST', '/api/v1/auth/login', body, headers=headers)
    except ApiFailure as error:
        if error.code != 'RATE_LIMITED' or os.environ.get('WORKSPACE_E2E_WAIT_LOGIN_QUOTA') != '1':
            raise
        # Docker can reuse an IP across suites, and Core counts logins in wall-clock minutes.
        time.sleep(60 - time.time() % 60 + 0.1)
        result = client.request('POST', '/api/v1/auth/login', body, headers=headers)
    assert result['user']['username']==username
    assert 'token' not in result,'session token must never be exposed'
    return result['user']
def send(client,conversation_id,target_agent_id,content,request_id):
    return client.request('POST',f'/api/v1/conversations/{conversation_id}/messages',{'content':content,'client_request_id':request_id,'target_agent_id':target_agent_id},{'Idempotency-Key':request_id},request_id)
def expect_validation(client,method,path,body,headers=None):
    try:
        client.request(method,path,body,headers)
        raise AssertionError(f'invalid input was accepted: {path}')
    except ApiFailure as error:
        assert error.status==400 and error.code=='VALIDATION_FAILED',(error.status,error.code,error)
def callback_helper(job_id=None,run_id=None,mode='duplicate'):
    args=[str(HELPER),'-mode',mode]
    if job_id:args.extend(['-job',job_id])
    if run_id:args.extend(['-run',run_id])
    result=subprocess.run(args,capture_output=True,text=True,timeout=30,check=False)
    assert result.returncode==0,result.stderr
    return [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
def assert_event_contract(events):
    assert events,'no SSE events received';seqs=[event['seq'] for event in events];assert seqs==list(range(1,len(events)+1)),f'event sequence invalid: {seqs}';types={event['type'] for event in events};assert {'run.started','message.delta','message.completed'}<=types,types;assert events[-1]['type'] in TERMINAL
def main():
    bad=Client()
    try:
        login(bad,password='demo123')
        raise AssertionError('7-character demo password was accepted')
    except ApiFailure as error:
        assert error.status==400 and error.code=='VALIDATION_FAILED'
    bad_type=Client();expect_validation(bad_type,'POST','/api/v1/auth/login',{'username':123,'password':'demo1234'});expect_validation(bad_type,'POST','/api/v1/auth/login',{'username':'demo','password':123});expect_validation(bad_type,'POST','/api/v1/auth/login',{'username':'demo','password':'demo1234','unexpected':True})
    evil=Client()
    try:
        login(evil,origin='http://evil.example')
        raise AssertionError('unlisted origin was accepted')
    except ApiFailure as error:
        assert error.status==403 and error.code=='FORBIDDEN'
    demo=Client();user=login(demo,origin='http://localhost:8080')
    assert demo.request('GET','/api/v1/health')['status']=='ok'
    expect_validation(demo,'POST','/api/v1/agents',{'name':123,'system_prompt':'x'});expect_validation(demo,'POST','/api/v1/agents',{'name':'x','system_prompt':123});expect_validation(demo,'POST','/api/v1/agents',{'name':'x','system_prompt':'x','unexpected':True});expect_validation(demo,'POST','/api/v1/agents',{'name':'x','avatar':'a'*500001})
    unicode_agent_name=f'unicode-{uuid.uuid4().hex[:8]}-'+'界'*60
    expect_validation(demo,'POST','/api/v1/agents',{'name':'界'*81,'system_prompt':'x'})
    agent=demo.request('POST','/api/v1/agents',{'name':unicode_agent_name,'system_prompt':'Return a concise end-to-end response.'})
    invalid_uuid='zzzzzzzz-zzzz-zzzz-zzzz-zzzzzzzzzzzz'
    expect_validation(demo,'GET',f'/api/v1/projects/{invalid_uuid}',None)
    expect_validation(demo,'POST','/api/v1/conversations',{'agent_id':123,'title':'bad'});expect_validation(demo,'POST','/api/v1/conversations',{'agent_id':agent['id'],'title':123});expect_validation(demo,'POST','/api/v1/conversations',{'agent_id':agent['id'],'title':'bad','unexpected':True})
    conversation=demo.request('POST','/api/v1/conversations',{'agent_id':agent['id'],'title':'Automated E2E'});cid=conversation['id'];assert conversation.get('project_id'),conversation
    listed=demo.request('GET','/api/v1/conversations')['items'];assert any(item['id']==cid and item.get('project_id')==conversation['project_id'] for item in listed),listed
    messages_path=f'/api/v1/conversations/{cid}/messages'
    validation_request=f'validation-{uuid.uuid4()}'
    expect_validation(demo,'POST',messages_path,{'content':'invalid target uuid','client_request_id':validation_request,'target_agent_id':invalid_uuid})
    expect_validation(demo,'POST',messages_path,{'content':'missing target','client_request_id':validation_request})
    expect_validation(demo,'POST',messages_path,{'content':'missing client request id','target_agent_id':agent['id']})
    expect_validation(demo,'POST',messages_path,{'content':123,'client_request_id':validation_request,'target_agent_id':agent['id']})
    expect_validation(demo,'POST',messages_path,{'content':'x','client_request_id':123,'target_agent_id':agent['id']})
    expect_validation(demo,'POST',messages_path,{'content':'x','client_request_id':'short','target_agent_id':agent['id']})
    expect_validation(demo,'POST',messages_path,{'content':'x','client_request_id':validation_request,'target_agent_id':agent['id'],'unexpected':True})
    expect_validation(demo,'POST',messages_path,{'content':'x','client_request_id':validation_request,'target_agent_id':agent['id']},headers={'Idempotency-Key':f'mismatch-{uuid.uuid4()}'})
    expect_validation(demo,'POST',messages_path,{'content':'x'*32001,'client_request_id':validation_request,'target_agent_id':agent['id']})
    first_request=f'e2e-send-{uuid.uuid4()}';sent=send(demo,cid,agent['id'],'请执行一次完整的端到端测试',first_request);assert sent['status'] in {'queued','running'};run_id=sent['run_id']
    events=demo.events(run_id);assert_event_contract(events);completed=events[-1];assert completed['type']=='message.completed',completed;final_content=completed['payload']['content'];assert final_content;assert '请执行一次完整的端到端测试' in final_content, 'current user prompt missing from model context'
    messages=demo.request('GET',f'/api/v1/conversations/{cid}/messages')['items'];assert len(messages)==2,messages;assert messages[0]['sender_type']=='user' and messages[0]['content']=='请执行一次完整的端到端测试';assert messages[1]['sender_type']=='agent' and messages[1]['content']==final_content;assert messages[1]['run_id']==run_id
    first_page=demo.request('GET',f'{messages_path}?limit=1');assert len(first_page['items'])==1 and first_page['has_more'] is True,first_page;assert first_page['next_after_seq']==messages[0]['seq'],first_page
    second_page=demo.request('GET',f"{messages_path}?after_seq={first_page['next_after_seq']}&limit=1");assert len(second_page['items'])==1 and second_page['has_more'] is False,second_page;assert second_page['items'][0]['id']==messages[1]['id'],second_page
    expect_validation(demo,'GET',f'{messages_path}?limit=0',None);expect_validation(demo,'GET',f'{messages_path}?limit=201',None);expect_validation(demo,'GET',f'{messages_path}?after_seq=-1',None)
    duplicate=send(demo,cid,agent['id'],'请执行一次完整的端到端测试',first_request);assert duplicate['duplicate'] is True;assert duplicate['run_id']==run_id;assert len(demo.request('GET',f'/api/v1/conversations/{cid}/messages')['items'])==2
    job_id=events[0]['payload']['job_id'];callbacks=callback_helper(job_id,run_id);assert len(callbacks)==2 and all(item['duplicate'] and item['accepted'] for item in callbacks);assert len(demo.request('GET',f'/api/v1/conversations/{cid}/messages')['items'])==2
    replay=demo.events(run_id,after=1);assert replay and replay[0]['seq']==2 and replay[-1]['type']=='message.completed'
    concurrent_conversation=demo.request('POST','/api/v1/conversations',{'agent_id':agent['id'],'title':'Concurrent idempotency'});concurrent_cid=concurrent_conversation['id'];concurrent_request=f'e2e-concurrent-{uuid.uuid4()}';concurrent_clients=[Client(),Client()];[login(item,origin='http://localhost:8080') for item in concurrent_clients]
    def concurrent_send(item):return send(item,concurrent_cid,concurrent_conversation['agent_id'],'同一条并发消息',concurrent_request)
    with ThreadPoolExecutor(max_workers=2) as pool:concurrent_results=list(pool.map(concurrent_send,concurrent_clients))
    assert len({item['message']['id'] for item in concurrent_results})==1,concurrent_results;assert len({item['run_id'] for item in concurrent_results})==1,concurrent_results;assert {item['duplicate'] for item in concurrent_results}=={False,True},concurrent_results;assert all(item['message']['content']=='同一条并发消息' for item in concurrent_results),concurrent_results
    concurrent_events=concurrent_clients[0].events(concurrent_results[0]['run_id']);assert concurrent_events[-1]['type']=='message.completed',concurrent_events[-1];concurrent_messages=concurrent_clients[0].request('GET',f'/api/v1/conversations/{concurrent_cid}/messages')['items'];assert len(concurrent_messages)==2,concurrent_messages
    other=Client();login(other,'other','demo1234',origin='http://127.0.0.1:8080')
    try:
        other.request('GET',f'/api/v1/conversations/{cid}/messages');raise AssertionError('cross-user message read was allowed')
    except ApiFailure as error:assert error.status==403 and error.code=='FORBIDDEN'
    cancel_request=f'e2e-cancel-{uuid.uuid4()}';cancelled_send=send(demo,cid,agent['id'],'这条消息将被立即取消',cancel_request);cancel_run_id=cancelled_send['run_id'];demo.request('POST',f'/api/v1/runs/{cancel_run_id}/cancel');cancel_events=demo.events(cancel_run_id);assert cancel_events[-1]['type']=='run.cancelled',cancel_events[-1]
    after_cancel=demo.request('GET',f'/api/v1/conversations/{cid}/messages')['items'];assert not any(item['sender_type']=='agent' and item['run_id']==cancel_run_id for item in after_cancel)
    retry_key=f'e2e-retry-{uuid.uuid4()}';retried=demo.request('POST',f'/api/v1/runs/{cancel_run_id}/retry',headers={'Idempotency-Key':retry_key});retried_same=demo.request('POST',f'/api/v1/runs/{cancel_run_id}/retry',headers={'Idempotency-Key':retry_key});assert retried_same['run_id']==retried['run_id'] and retried_same['duplicate'] is True,(retried,retried_same)
    try:
        demo.request('POST',f'/api/v1/runs/{cancel_run_id}/retry',headers={'Idempotency-Key':f'e2e-retry-active-{uuid.uuid4()}'});raise AssertionError('second active retry was allowed')
    except ApiFailure as error:assert error.status==409 and error.code=='CONFLICT',(error.status,error.code)
    retry_events=demo.events(retried['run_id']);assert retry_events[-1]['type']=='message.completed',retry_events[-1]
    retried_other=demo.request('POST',f'/api/v1/runs/{cancel_run_id}/retry',headers={'Idempotency-Key':f'e2e-retry-other-{uuid.uuid4()}'});assert retried_other['run_id']!=retried['run_id'] and retried_other['duplicate'] is False
    retry_other_events=demo.events(retried_other['run_id']);assert retry_other_events[-1]['type']=='message.completed',retry_other_events[-1]
    retried_again=demo.request('POST',f'/api/v1/runs/{cancel_run_id}/retry',headers={'Idempotency-Key':retry_key});assert retried_again['run_id']==retried['run_id'] and retried_again['duplicate'] is True
    after_retry=demo.request('GET',f'/api/v1/conversations/{cid}/messages')['items'];assert all(any(item['sender_type']=='agent' and item['run_id']==retry_run_id for item in after_retry) for retry_run_id in (retried['run_id'],retried_other['run_id']));trigger_messages=[item for item in after_retry if item['sender_type']=='user' and item['content']=='这条消息将被立即取消'];assert len(trigger_messages)==1 and trigger_messages[0]['run_id']==retried_other['run_id'],trigger_messages
    prompt = 'Use the separate prompt'
    standalone = demo.request('POST', f'/api/v1/conversations/{cid}/runs',
                              {'prompt': prompt, 'target_agent_id': agent['id'], 'client_request_id': str(uuid.uuid4())})
    assert 'message' not in standalone
    assert_event_contract(demo.events(standalone['run_id']))
    history = demo.request('GET', f'/api/v1/conversations/{cid}/messages')['items']
    assert len(history) == len(after_retry) + 1
    assert history[-1]['sender_type'] == 'agent' and prompt in history[-1]['content']
    print(json.dumps({'status':'PASS','user':user['username'],'conversation_id':cid,'first_run_id':run_id,'event_count':len(events),'validation_types':'PASS','unknown_fields_and_lengths':'PASS','unicode_codepoint_validation':'PASS','concurrent_send_idempotency':'PASS','duplicate_callback':'PASS','sse_replay':'PASS','cross_user_denied':'PASS','message_pagination':'PASS','retry_idempotency':'PASS','cancel_and_retry':'PASS','standalone_run':'PASS'},ensure_ascii=False));return 0
if __name__=='__main__':sys.exit(main())
