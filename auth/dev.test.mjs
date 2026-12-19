import {test} from 'node:test'
import assert from 'node:assert/strict'
import {generateKeyPairSync, sign} from 'node:crypto'
import * as oidc from 'openid-client'
import {devEndpoint, origin, localAssets} from './dev.mjs'
import {gateway} from './server.mjs'

test('local identity test only serves public assets and accepts Logto cloud origins', async () => {
  assert.equal(devEndpoint('https://tenant.logto.app'),'https://tenant.logto.app')
  for (const url of ['http://tenant.logto.app','https://tenant.logto.app/oidc','https://other.example','https://tenant.logto.app@other.example']) {
    assert.throws(() => devEndpoint(url))
  }
  for (const path of ['/.env.local','/auth/.env.local','/../auth/dev.mjs','/%2e%2e%2fauth%2fserver.mjs']) {
    assert.equal((await localAssets(origin+path,{method:'GET'})).status,404)
  }
  assert.equal((await localAssets(origin+'/api/collector',{method:'POST'})).status,503)
  assert.match((await localAssets(origin+'/app.mjs',{method:'GET'})).headers.get('content-type'),/javascript/)
})

test('openid-client sends PKCE, validates the callback and opens the real workspace',async t=>{
  const tenant='https://tenant.logto.app', issuer=tenant+'/oidc'
  const {privateKey}=generateKeyPairSync('rsa',{modulusLength:2048})
  const encode=value=>Buffer.from(JSON.stringify(value)).toString('base64url')
  const config=new oidc.Configuration({
    issuer, authorization_endpoint:issuer+'/auth',token_endpoint:issuer+'/token',end_session_endpoint:issuer+'/session/end'
  },'test-client',undefined,oidc.ClientSecretBasic('test-only'))
  const app=gateway(oidc,config,origin,tenant,origin,localAssets)
  await new Promise(resolve=>app.listen(0,'127.0.0.1',resolve))
  t.after(()=>app.close())
  const base='http://127.0.0.1:'+app.address().port
  const call=(path,cookie='',method='GET')=>fetch(base+path,{method,headers:{cookie,origin},redirect:'manual'})
  const cookie=r=>r.headers.get('set-cookie').split(';')[0]
  const login=await call('/auth/login')
  assert.match(login.headers.get('set-cookie'),/Secure; HttpOnly; SameSite=Lax/)
  const params=new URL(login.headers.get('location')).searchParams
  assert.equal(params.get('redirect_uri'),origin+'/auth/callback')
  assert.equal(params.get('code_challenge_method'),'S256')
  assert.ok(params.get('nonce') && params.get('state'))
  config[oidc.customFetch]=async (url,options)=>{
    assert.equal(String(url),issuer+'/token')
    const body=new URLSearchParams(options.body)
    assert.equal(body.get('redirect_uri'),origin+'/auth/callback')
    assert.equal(await oidc.calculatePKCECodeChallenge(body.get('code_verifier')),params.get('code_challenge'))
    const now=Math.floor(Date.now()/1000)
    const payload={iss:issuer,sub:'test',aud:'test-client',iat:now,exp:now+300,nonce:params.get('nonce')}
    const data=encode({alg:'RS256'})+'.'+encode(payload)
    const id_token=data+'.'+sign('sha256',Buffer.from(data),privateKey).toString('base64url')
    return Response.json({access_token:'test',token_type:'Bearer',id_token})
  }
  const response=await call('/auth/callback?code=test&state='+params.get('state'),cookie(login))
  assert.equal(response.status,303)
  const sid=cookie(response)
  const page=await (await call('/',sid)).text()
  assert.match(page,/data-account="[a-f0-9]{64}"/)
  assert.match(page,/微信绑定与安全/)
  for (const [key,section] of [['wechat','security'],['email','email'],['phone','phone']]) {
    const target=new URL((await call('/auth/'+key,sid)).headers.get('location'))
    assert.equal(target.origin+target.pathname,tenant+'/account/'+section)
    assert.equal(target.searchParams.get('redirect'),origin+'/')
  }
  const logout=await call('/auth/logout',sid,'POST')
  assert.equal(new URL(logout.headers.get('location')).searchParams.get('post_logout_redirect_uri'),origin+'/')
  assert.equal((await call('/app.mjs',sid)).status,401)
})
