import {test} from 'node:test'
import assert from 'node:assert/strict'
import {createServer} from 'node:http'
import {gateway} from './server.mjs'
test('login, protected routes, binding, logout and replay',async t=>{
  const listen=async server=>{
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve))
    t.after(()=>server.close())
    return 'http://127.0.0.1:'+server.address().port
  }
  const backend=await listen(createServer((req,res)=>{
    assert.equal(req.headers.cookie,undefined)
    res.setHeader('content-type','text/html')
    res.end('<body><span class="topdate"></span></body>')
  }))
  const origin='https://desk.example'
  const provider={
    randomState:()=> 'state',randomNonce:()=> 'nonce',randomPKCECodeVerifier:()=> 'secret',
    calculatePKCECodeChallenge:()=> 'challenge',buildAuthorizationUrl:()=> 'https://id.example/login',
    authorizationCodeGrant:(_,url,checks)=>{
      assert.equal(checks.expectedState,url.searchParams.get('state'))
      assert.equal(checks.expectedNonce,'nonce')
      assert.equal(checks.pkceCodeVerifier,'secret')
      return {claims:()=>({iss:'issuer',sub:'alice'})}
    },
    buildEndSessionUrl:()=> 'https://id.example/end'
  }
  const base=await listen(gateway(provider,{clientMetadata:()=>({client_id:'desk'})},origin,'https://id.example',backend))
  const get=(path,cookie='',method='GET',source=origin)=>fetch(base+path,{method,redirect:'manual',headers:{cookie,origin:source}})
  const cookie=r=>r.headers.get('set-cookie').split(';')[0]
  assert.equal((await get('/api/collector')).status,401)
  const flow=cookie(await get('/auth/login'))
  const cb='/auth/callback?state=state&code=abc'
  const sid=cookie(await get(cb,flow))
  assert.equal((await get(cb,flow)).status,400)
  assert.match(await (await get('/',sid)).text(),/data-account="[a-f0-9]{64}"/)
  assert.match((await get('/auth/wechat',sid)).headers.get('location'),/account\/security/)
  assert.equal((await get('/api/collector',sid,'POST','https://other.example')).status,403)
  assert.equal((await get('/auth/logout',sid,'POST')).status,303)
  assert.equal((await get('/api/collector',sid)).status,401)
})
