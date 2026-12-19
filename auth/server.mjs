import {createServer} from 'node:http'
import {randomBytes, createHash} from 'node:crypto'

export function gateway(oidc, config, origin, tenant, upstream='http://127.0.0.1:8080',requestUpstream=fetch) {
  const sessions = new Map()
  const callback = origin + '/auth/callback'
  const timer = setInterval(() => {
    for (const [key, value] of sessions) if (value.until <= Date.now()) sessions.delete(key)
  }, 60000).unref()
  const server = createServer(async (req,res) => {
    res.setHeader('Cache-Control','private, no-store')
    res.setHeader('Referrer-Policy','no-referrer')
    res.setHeader('X-Frame-Options','DENY')
    const send = (status,body='') => { res.writeHead(status); res.end(body) }
    const redirect = location => { res.setHeader('Location',String(location)); send(303) }
    const key = req.headers.cookie?.match(/(?:^|; *)__Host-desk=([\w-]+)/)?.[1]
    const session = sessions.get(key)
    const active = session?.until > Date.now()
    function replace(data,seconds) {
      sessions.delete(key)
      const id = randomBytes(32).toString('base64url')
      if (seconds) sessions.set(id,{...data,until:Date.now()+seconds*1000})
      res.setHeader('Set-Cookie','__Host-desk='+id+'; Secure; HttpOnly; SameSite=Lax; Path=/; Max-Age='+seconds)
    }
    try {
      const url = new URL(req.url,origin)
      if (url.origin!==origin || !['GET','HEAD','POST'].includes(req.method)) return send(400)
      const path = url.pathname
      if (req.method==='POST' && req.headers.origin!==origin) return send(403)
      if (path==='/auth/logout' && req.method==='POST') {
        replace({},0)
        return redirect(oidc.buildEndSessionUrl(config,{id_token_hint:session?.hint,post_logout_redirect_uri:origin+'/',client_id:config.clientMetadata().client_id}))
      }
      if (path==='/auth/callback') {
        if (!active || !session.checks) return send(400)
        sessions.delete(key)
        const tokens = await oidc.authorizationCodeGrant(config,url,session.checks)
        const claims = tokens.claims()
        if (!claims?.sub) return send(403)
        const user = createHash('sha256').update(JSON.stringify([claims.iss,claims.sub])).digest('hex')
        replace({user,hint:tokens.id_token},3600)
        return redirect('/')
      }
      if (path==='/auth/login' && req.method==='GET') {
        if (active && session.user) return redirect('/')
        if (sessions.size>=10000) return send(503)
        const state=oidc.randomState(), nonce=oidc.randomNonce(), verifier=oidc.randomPKCECodeVerifier()
        const target=oidc.buildAuthorizationUrl(config,{
          redirect_uri:callback,scope:'openid',state,nonce,response_type:'code',
          code_challenge_method:'S256',code_challenge:await oidc.calculatePKCECodeChallenge(verifier)
        })
        replace({checks:{expectedState:state,expectedNonce:nonce,pkceCodeVerifier:verifier}},600)
        return redirect(target)
      }
      if (!active || !session.user) {
        if (req.method!=='GET' || !['/','/index.html'].includes(path)) return send(401)
        res.setHeader('Content-Type','text/html; charset=utf-8')
        return send(200,'<!doctype html><meta name="viewport" content="width=device-width"><title>登录 · 反身性研究台</title><body style="background:#f6f5ef;color:#172c25;text-align:center;padding:18vh 1rem;font:16px system-ui"><small>REFLEX DESK</small><h1>反身性研究台</h1><p>使用邮箱或手机号注册和登录，登录后可绑定微信。</p><br><a style="background:#172c25;color:white;padding:12px 28px;border-radius:8px" href="/auth/login">注册 / 登录</a>')
      }
      const pages={'/auth/wechat':'security','/auth/email':'email','/auth/phone':'phone'}
      if (pages[path]) return redirect(tenant+'/account/'+pages[path]+'?redirect='+encodeURIComponent(origin+'/'))
      const headers={}
      if (req.headers['content-type']) headers['content-type']=req.headers['content-type']
      const response=await requestUpstream(upstream+path+url.search,{
        method:req.method,headers,redirect:'error',signal:AbortSignal.timeout(120000),
        ...(req.method==='POST'?{body:req,duplex:'half'}:{})
      })
      const type=response.headers.get('content-type') || 'application/octet-stream'
      res.setHeader('Content-Type',type)
      let body=Buffer.from(await response.arrayBuffer())
      if (type.startsWith('text/html') && req.method==='GET' && response.ok) {
        const html=body.toString()
        if (!html.includes('<body>') || !html.includes('<span class="topdate"')) return send(502)
        body=html.replace('<body>','<body data-account="'+session.user+'">')
          .replace('<span class="topdate"',`<details style="position:relative;z-index:100"><summary style="cursor:pointer;white-space:nowrap">我的账号</summary>
          <div style="position:absolute;right:0;background:white;color:#172c25;padding:16px;width:160px;line-height:2.4;box-shadow:0 6px 28px #0002;border-radius:10px">
          <a href="/auth/wechat">微信绑定与安全</a><br><a href="/auth/email">管理邮箱</a><br><a href="/auth/phone">管理手机号</a>
          <form method="post" action="/auth/logout"><button>退出登录</button></form></div></details><span class="topdate"`)
      }
      send(response.status,body)
    } catch {
      res.setHeader('Content-Type','text/html; charset=utf-8')
      send(502,'请求失败，请<a href="/">返回首页重试</a>')
    }
  })
  return server.on('close',()=>clearInterval(timer))
}
