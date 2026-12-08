import json, time, base64, urllib.request, subprocess
from playwright.sync_api import sync_playwright
URL='http://127.0.0.1:18080'
def req(path, body=None, token=''):
 r=urllib.request.Request(URL+path,data=None if body is None else json.dumps(body).encode(),headers={'Content-Type':'application/json','X-Auth-Token':token})
 with urllib.request.urlopen(r,timeout=5) as f: return json.load(f)
def wait(fn,seconds=30):
 end=time.time()+seconds
 while time.time()<end:
  try:
   result=fn()
   if result:return result
  except Exception:pass
  time.sleep(.2)
 raise AssertionError('Timeout')
admin=req('/api/login',{'username':'admin','password':'admin123'})['token']
users={u:req('/api/login',{'username':u,'password':u+'123'})['token'] for u in ('alice','bob')}
image=base64.b64encode(b'P6\n256 192\n255\n'+bytes([80,130,210])*(256*192)).decode()
def submit(token):return req('/api/jobs',{'filename':'recovery.ppm','image_base64':image,'op':'gaussian_blur','priority':'normal','tile_size':64,'demo_delay_ms':700},token)['job_id']
with sync_playwright() as p:
 browser=p.chromium.launch(channel='msedge',headless=True)
 page=browser.new_page(viewport={'width':1280,'height':720}); errors=[]
 page.on('pageerror',lambda e: errors.append(str(e)))
 page.goto(URL); page.evaluate('(t)=>localStorage.setItem("os_token",t)',admin); page.reload()
 page.wait_for_selector('#appView:not(.hidden)')
 jobs=[submit(users[u]) for u in users]
 ov=req('/api/admin/overview',token=admin)
 worker=next(w for w in ov['workers'] if w['busy'])
 req('/api/admin/workers/'+str(worker['pid'])+'/kill',{},admin)
 wait(lambda:any(s.get('recovery_generation',0)>0 for s in req('/api/admin/overview',token=admin)['timeline']))
 assert page.evaluate('jobColor(1)!==jobColor(2) && jobColor(1)!==jobColor(1,1)')
 print('[PASS] Distinct job and recovery colors; worker retry generation',flush=True)
 page.locator('#nav-scheduler').click()
 token=page.evaluate('state.token')
 subprocess.run(['docker','kill','-s','SIGKILL','parallel-img-review'],check=True,capture_output=True)
 time.sleep(1)
 subprocess.run(['docker','start','parallel-img-review'],check=True,capture_output=True)
 wait(lambda:req('/api/me',token=token))
 wait(lambda:page.evaluate('state.lastOverview && state.lastOverview.now_ms > Date.now()-3000'))
 assert page.evaluate('state.token')==token
 page.reload(); page.wait_for_selector('#appView:not(.hidden)')
 assert page.evaluate('state.activeTab')=='scheduler'
 print('[PASS] Session survives SIGKILL; page reconnects without refresh; tab survives refresh',flush=True)
 for user,jid in zip(users,jobs):
  j=wait(lambda:(lambda j:j if j['status']=='COMPLETED' else None)(req('/api/jobs/'+str(jid),token=users[user])))
  recovered=[t for t in j['tiles'] if t['retry_count']>0]
  if recovered:
   page.goto(URL+'/?job='+str(jid)+'#workspace')
   page.evaluate('(t)=>localStorage.setItem("os_token",t)',users[user]);page.reload();page.wait_for_selector('#appView:not(.hidden)')
   page.locator('#tileHistory').evaluate('(el)=>el.open=true');tid=recovered[0]['tile_id'];page.locator('#tileSelect').select_option(str(tid))
   page.evaluate('window.scrollTo(0,300)');page.wait_for_timeout(300);scroll_before=page.evaluate('scrollY')
   page.reload();page.wait_for_selector('#appView:not(.hidden)');page.wait_for_timeout(800)
   assert page.evaluate('state.selectedTileId')==tid
   assert page.evaluate('state.selectedJobId')==jid
   assert 'Recovered' in page.locator('#tileSelect option:checked').inner_text() or '\u6545\u969c\u6062\u590d' in page.locator('#tileSelect option:checked').inner_text()
   assert abs(page.evaluate('scrollY')-scroll_before)<30, (scroll_before,page.evaluate('scrollY'))
   print('[PASS] Owner recovery label, selected job/tile and scroll restored',flush=True)
 assert not errors,errors
 browser.close()
print('[PASS] Browser JavaScript errors: 0',flush=True)


